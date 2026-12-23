#define _GNU_SOURCE 1   /* Senran v8: cpu_set_t/sched_setaffinity (must precede every header) */
/*
 * SDL_GPU backend (RECOMP_GFX=gpu): render targets/textures/draws on the real GPU, translating
 * each draw's own GXP programs to SPIR-V (usse_spirv.c) instead of running them in the CPU
 * interpreter. A draw whose programs don't translate (see usse_spirv.h's coverage) falls back to
 * the software backend for that one draw -- gfx_soft_draw still writes straight into the target's
 * guest memory, so around a fallback this file downloads/uploads the GPU texture to keep guest
 * memory and the GPU texture in sync (see target_sync_for_cpu/target_sync_for_gpu).
 *
 * Scope (first real version, Shovel Knight-sized): one colour target at a time plus whatever
 * offscreen targets the game uses, a simple (address, format, width, height, content-hash)
 * texture cache, a pipeline cache keyed by (vprog, fprog, blend/depth/stencil/cull state), and a
 * readback path for presentation and RECOMP_SHOT. Vertex fetch reuses gfx_soft.c's
 * gfx_fetch_vertex_pa (same attribute packing as the CPU path) into a per-draw storage buffer
 * instead of a local UsseInst -- see usse_spirv.h for why the GPU vertex shader can just read
 * that directly. Every primitive (list/strip/fan) is expanded into a flat triangle list on the
 * CPU before upload (gfx.h's gfx_prim_tri), so the GPU draw is always a plain SDL_GPU_PRIMITIVETYPE_TRIANGLELIST
 * of 3*ntriangles sequential vertices -- simpler than threading index buffers and strip/fan
 * topology through the translator's gl_VertexIndex-only vertex-fetch model.
 */
#include <SDL3/SDL.h>
#include "gpulock.h"   /* every SDL submit/fence call below is the locked one: Homebrew SDL 3.4.16's Metal fence race, see that header */
#include "gaps.h"   /* GAPS-01 */
#include "target_scale.h"
#include "thread_place.h" /* Senran v10: build/fence helpers on little cores */   /* RECOMP_TARGET_SCALE's rules (UC-LAMP: factor 0) */
#include "fsr/fsr.h"
#include "vk_caps.h"   /* ANDROID-PERF-07 */
#include "tex_caps.h"   /* ANDROID-PERF-06 */
#ifdef __ANDROID__
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#endif
#include "view_swz.h"
#include "shadow_ident.h"   /* Senran v90: identity depth-view gate + reject reasons */
#include "bind_memo.h"      /* Senran v91: negative target_view memo */
#include "tex_index.h"      /* texture hint index, 4-way (texhash scan avoidance) */
#include "shader_predict.h" /* vc217: predicted-shader pass gate (Android Vulkan too) */
#include "mapped_cache.h"   /* Senran v99 stage 1 persistent index cache rules */
#include "ring_dedup.h"     /* Senran v103 within-batch exact ring-copy dedup */
#include "effects_shadow.h" /* Senran v112 effects/shadow modes + classification */
#include "mob_low.h"        /* Senran v193 mob pairs/geometry (vc217: tag, never skip) */
#include "half_layer.h"     /* vc217 candidate: mob pct / particle 0.5x layers */
#include "desc_census.h"    /* descriptor-layout census (diagnostic only) */
#include "sub3d.h"          /* Senran v116 sub-1x 3D layer classification */
#include "render_scale.h"   /* main resolution 1x..6x, quarter units */
#include "serial_gap.h"     /* guest/render serial gap counters */
#include "view_u16.h"
#include "pass_count.h"
#include "rame_census.h"  /* census rame 2026-12-23: counter-only, env-gated */
#include "timing_gate.h"  /* per-draw timer gate: fence stats alone must not enable timers */
#include "target_rows.h"
#ifdef __linux__
#include <sched.h>   /* Senran v8: build-worker affinity */
#include <malloc.h>   /* Senran v75: heap purge at the mem-log tick (mallopt M_PURGE / malloc_trim) */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "rt.h"
#include "gfx.h"
#include "usse.h"
#include "usse_spirv.h"
#include "viewport_map.h"
#include "guestwatch.h"
#include "metrics.h"
#include "settings.h"
#include "../core/platform_defaults.h"
#include "ssao.h"
#include "texpack.h"
#ifdef RECOMP_MTL_ARCHIVE
#include "mtl_archive.h"   /* this machine's archive of Metal's compiles (macOS) */
#endif
#include "vk_shaders.h"   /* the built-in shaders' SPIR-V twins (runtime/gfx/shaders/build.sh), for Vulkan */
/* RECOMP_GPU_STATS=1 timing: microseconds per frame in each stage of gfx_gpu_draw */
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>
#ifndef _WIN32
#include <sys/utsname.h>
#endif
#include "gxp_index.h"
#include "platform.h"   /* (plat_cpu_count) */
#include <pthread.h>
#ifdef __APPLE__
#include <pthread/qos.h>
#elif defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#endif
static int trace_sync(void);
static int uniform_slim_on(void) { static int v=-1; if(v<0){const char*e=getenv("RECOMP_UNIFORM_SLIM"); v=!(e&&*e=='0');} return v; } /* v106 default on, =0 v105 layout */
/* The per-draw timers below (the t_* accumulators and the hitch thresholds) read the clock ~20 times a draw
 * whether or not anything prints them: clock_gettime/mach_absolute_time was 5.5-6% of the render thread's
 * on-CPU time at every render scale, ~1 ms per heavy frame (comment estimate, not a phone A/B). us_now()
 * returns 0 unless something reads the timers -- RECOMP_GPU_STATS, RECOMP_HITCH_LOG/diag_hitch,
 * record-stats (incl. the rame census), the full metrics overlay (level 2 only), or RECOMP_GPU_TIMERS=1
 * to force them on (=0 forces them off, overlay included: the A/B of the clock reads) -- resolved once,
 * except the full-overlay request. RECOMP_GPU_FENCE_STATS and the perflog CSV are NOT reasons: the launch
 * sets fence stats =1 for the HUD GPU row, and Kirim log needs the perflog CSV, but neither may tax every
 * draw; the CSV's timer-derived columns read -1 (not collected) instead. Fence marks stamp themselves
 * with plat_now_us() directly (timing_gate.h), so normal play no longer pays per-draw clock reads just
 * because fence stats or the CSV exist. Every us_now() use is an accumulator or a threshold
 * test, so zeros are harmless; the metrics line's render time is gfx_dispatch.c's own clock. */
static int record_stats_on(void);   /* defined below; its record/issue split reads us_now() */
static int timing_on(void) {
	static int v = -1, off;   /* off: RECOMP_GPU_TIMERS=0, which also keeps the full overlay's timers off */
	if (v < 0) {
		extern int settings_int(const char *, int);
		v = recomp_timing_base_on(getenv("RECOMP_GPU_TIMERS"), getenv("RECOMP_GPU_STATS"),
		                          getenv("RECOMP_HITCH_LOG"), settings_int("diag_hitch", 0),
		                          record_stats_on(), &off);
	}
	return recomp_timing_on(v, off, metrics_timers_wanted());   /* (only the full overlay shows the build/wait/step times: on while it does; perflog alone never) */
}
static uint64_t us_now(void) { return timing_on() ? plat_now_us() : 0; }
/* Senran v72 CPU-lean bits (RECOMP_CPU_LEAN, launch sets 15; 0 = v71 paths):
 * 1 depthf from PipeEntry field (was usse_get(content-hash) garbage decode),
 * 2 setup lean (no double zeroing, skip empty secondary, sa pointer),
 * 4 issue lean (uniform tail-first compare, partial sampler/storage bind),
 * 8 hud_layout guard when no HUD draws. All pixel-identical by construction. */
static int cpu_lean(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_CPU_LEAN"); v = e ? atoi(e) : 0; } return v; }
/* Senran v83 CPU-lean2: cache per-draw getenv/settings lookups (ring sizes, shadow filter,
 * anisotropy) and hash-index the shadow-unit memo. RECOMP_CPU_LEAN2=0 restores v82 lookups. */
static int cpu_lean2(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_CPU_LEAN2"); v = !(e && *e == '0'); } return v; }
/* Senran v36 (v35 crash: host null deref + bad_alloc after ~957 s): checked allocation
 * in the hot paths. oom_log is rate-limited; callers skip the upload/sync/readback
 * instead of dereferencing NULL (stale texture/target for that frame, logged) -- only
 * batch growth with no capacity at all aborts, with this line in the log first. */
static void oom_log(const char *what, size_t n) { static int said; if (said++ < 16) fprintf(stderr, "    gpu: out of memory allocating %zu bytes for %s: skipping this operation\n", n, what); }
static uint32_t n_shader_builds, n_vring_wraps;
/* RECOMP_HITCH_LOG=ms (display.c): a presented frame longer than that logs what the renderer did in it.
 * These count this frame's first-use work (a shader translated, cross-compiled and compiled; a pipeline
 * created; a texture uploaded) and its waits (a target download, a readback, a ring wrap), snapshotted
 * at present (gfx_gpu_last_frame_costs) */
static int hitch_log(void) { static int v = -1; if (v < 0) { extern int settings_int(const char *, int); const char *e = getenv("RECOMP_HITCH_LOG"); v = e && *e ? atoi(e) > 0 : settings_int("diag_hitch", 0) != 0; } return v; } /* v107 diag toggle */
static uint32_t n_pipe_builds, n_tgt_downloads, n_readback_waits, n_ring_waits;
static uint64_t t_pipe_build, t_tgt_download, t_readback_wait, t_ring_wait, t_shader_xlate, t_shader_msl, t_shader_compile, t_vfetch_max;
static uint32_t n_shader_cached;   /* shaders whose MSL came from the cache this frame (msl_cache_get) */
static GfxGpuFrameCosts last_costs;
void gfx_gpu_last_frame_costs(GfxGpuFrameCosts *out) { *out = last_costs; }
int gfx_gpu_perf_steps(uint64_t *us, int n) {   /* (DECKPERF-01: the performance log's step columns; the same buckets as RECOMP_GPU_STATS' "gpu time" line) */
	const GfxGpuFrameCosts *c = &last_costs;
	if (!c->timers_collected) return 0;   /* perflog alone: steps not collected, the CSV columns read -1, never a measured 0.00 */
	const uint64_t v[GFX_PERF_STEPS] = { c->t_total, c->t_setup, c->t_vfetch, c->t_shader, c->t_pipe_get, c->t_vbuf, c->t_bind, c->t_texhash, c->t_texup, c->t_scene_sync, c->t_pass, c->t_submit };
	int k = 0; for (; k < n && k < GFX_PERF_STEPS; k++) us[k] = v[k];
	return k;
}
/* the full performance overlay and the perflog (metrics.c, once a game frame while either wants costs): the frame just
 * presented's shader and pipeline builds and their time, texture uploads, waits (target downloads, readbacks, ring
 * wraps) and draws skipped for an unfinished build; 0 on the software backend. The counts are always real; build_us /
 * wait_us are UINT64_MAX when that frame's per-draw timers did not run (perflog alone, RECOMP_GPU_TIMERS=0), so the
 * CSV/snapshot prints -1 (not collected) instead of a measured-looking 0.00 */
static SDL_GPUDevice *gpu(void);
int gfx_gpu_overlay_costs(uint32_t *builds, uint32_t *uploads, uint32_t *skipped, uint64_t *build_us, uint64_t *wait_us) {
	if (!gpu()) return 0;
	const GfxGpuFrameCosts *c = &last_costs;
	*builds = c->shaders + c->pipes; *uploads = c->tex_uploads; *skipped = c->skipped;
	if (c->timers_collected) { *build_us = c->t_shader + c->t_pipe; *wait_us = c->t_tgt_download + c->t_readback_wait + c->t_ring_wait; }
	else *build_us = *wait_us = UINT64_MAX;
	return 1;
}
/* Senran v42 ring diet: sizes env-tunable in MiB (RECOMP_VRING_MB etc), defaults the old
 * desktop sizes; the Android launch sets 32/4/8/16 -- Senran's per-frame ring traffic is a
 * few MB, so the old 288 MiB of rings (GPU+transfer) mostly sat resident. Wrap waits are
 * bounded by ring_wait_region; a draw over the vertex ring still soft-falls-back. */
static uint32_t ring_mb(const char *env, uint32_t def) {
	if (cpu_lean2()) { static struct { const char *env; uint32_t v; } cache[8]; static int n;
		for (int i = 0; i < n; i++) if (cache[i].env == env) return cache[i].v;
		const char *e = getenv(env); int x = e ? atoi(e) : 0; uint32_t v = x > 0 ? (uint32_t)x : def;
		if (n < 8) { cache[n].env = env; cache[n].v = v; n++; } return v; }
	const char *e = getenv(env); int v = e ? atoi(e) : 0; return v > 0 ? (uint32_t)v : def; }
#define VRING_WORDS (ring_mb("RECOMP_VRING_MB", 64) << 18)   /* vertex ring words (64 MB default) */
static SDL_GPUBuffer *vring; static SDL_GPUTransferBuffer *vring_xfer; static uint32_t vring_pos;   /* in words */
#define IRING_WORDS (ring_mb("RECOMP_IRING_MB", 16) << 18)   /* index ring words (16 MB default) */
static SDL_GPUBuffer *iring; static SDL_GPUTransferBuffer *iring_xfer; static uint32_t iring_pos;
/* the LDST window ring: the 64 KB guest-memory windows a vertex or fragment program's LDSTs read through
 * (usse_spirv.h's USSE_LDST_WINDOW), placed at any word offset (the draw's window table carries it). It replaced a
 * GPU buffer and a transfer buffer created, filled and released for every such draw: free on Metal, 8 ms of
 * Uncharted's render thread a frame on Vulkan (an RTX 5070 Ti at 42-46 fps, CPU-bound) */
#define WRING_WORDS (ring_mb("RECOMP_WRING_MB", 32) << 18)   /* LDST window ring words (32 MB default) */
static SDL_GPUBuffer *wring; static SDL_GPUTransferBuffer *wring_xfer; static uint32_t wring_pos;   /* in words */
static uint32_t bw_lo = ~0u, bw_hi, bwr_lo = ~0u, bwr_hi;   /* the pending batch's window words: written this batch (its one upload), and referenced (its fence) */
static uint32_t n_ldst_new, n_ldst_reused;   /* this frame's windows placed / reused */
/* Senran v8: the three ring transfer buffers stay mapped across a batch's draws and are
 * unmapped once in batch_flush_body, just before the copy pass that uploads them. Before,
 * every draw mapped+unmapped each ring it touched (hundreds of pairs a frame in a crowd);
 * on Vulkan an unmap of a non-coherent allocation flushes mapped ranges, so the per-draw
 * pairs could cost far more than the pointer hand-out they look like. Writes still go only
 * to ring regions ring_wait_region has cleared, exactly as before. RECOMP_RING_PERSIST_MAP=0
 * restores per-draw map/unmap. */
static uint32_t *vring_map, *iring_map, *wring_map;
static int ring_persist_map(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_RING_PERSIST_MAP"); v = !(e && *e == '0'); } return v; }
static uint32_t *ring_map(SDL_GPUTransferBuffer *xb, uint32_t **slot) {
	if (!*slot) *slot = (uint32_t *)SDL_MapGPUTransferBuffer(gpu(), xb, false);
	return *slot;
}
static void ring_unmap(SDL_GPUTransferBuffer *xb, uint32_t **slot) {
	if (*slot && !ring_persist_map()) { SDL_UnmapGPUTransferBuffer(gpu(), xb); *slot = 0; }
}
static void ring_unmap_all(void) {   /* batch_flush_body, before the upload copy pass */
	if (vring_map) { SDL_UnmapGPUTransferBuffer(gpu(), vring_xfer); vring_map = 0; }
	if (iring_map) { SDL_UnmapGPUTransferBuffer(gpu(), iring_xfer); iring_map = 0; }
	if (wring_map) { SDL_UnmapGPUTransferBuffer(gpu(), wring_xfer); wring_map = 0; }
}
static int frag_ldst_mem_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_GPU_FRAG_LDST_MEM"); v = e && *e && *e != '0'; } return v; }   /* RECOMP_GPU_FRAG_LDST_MEM=1 (a pack opt-in): fragment LDST pointers outside a usable colour target read guest-memory windows on the GPU */
static int no_indexed(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_GPU_NO_INDEXED") != 0; return v; }   /* RECOMP_GPU_NO_INDEXED=1: one record per index, as before */
static uint64_t t_up_decode, t_up_xfer, t_up_submit;   /* (RECOMP_GPU_STATS) the texture uploads' decode, transfer buffers (create, map, copy), command buffer (acquire, submit, release) */
static uint32_t n_view_r32, n_view_rgba32;   /* Senran v25: view passes by destination format */
static uint64_t t_vfetch, t_texhash, t_texup, t_tsync, t_view, t_submit, t_shader, t_pipe, t_bind, t_setup, t_vbuf, t_pass, t_total, t_map, t_acq, t_scene_sync;
/* Senran v68: recording instrumentation (RECOMP_RECORD_STATS=1), one line/sec at present.
 * Splits pass_ms into record-tail vs issue/flush and counts the SDL state work per draw,
 * so the burn recording cost (~19-21 ms at 800-900 draws) names its sub-cost before any
 * uniform-trim/raw-Vulkan change. Counters only in issue_draws; two extra clocks per draw
 * around the bounds/mix test and the uniform fill. Off = one cached getenv test. */
static struct { uint64_t t_record, t_issue, t_bounds, t_uniform, t_hud;
	uint32_t draws, issued, pipe_bind, vp_set, sc_set, stencil_set, storage_bind,
		vu_push, vu_same, fu_push, fu_same, fsamp_bind, fsamp_same,
		vsamp_bind, vsamp_same, index_bind, draw_calls, merge_cand, merge_runs; } rec_stats;
static uint64_t merge_cand_total, merge_draw_total;   /* v83: consecutive same-state draws (log-only merge evidence) */
static DescCensus desc_census;   /* descriptor-layout census: noted in issue_draws only while record-stats (Diagnostik) is on, reported+reset with the gpu record line */
/* Senran v86 efficiency counters (gpu mem2 line): fetch copies full-rect vs
 * DONT_CARE, texture-budget trims after upload, blended draws and their
 * fragment sampler units (the sampled-blend load, counted where fs is known). */
static uint64_t n_fetch_full, n_fetch_dontcare, n_tex_trim_evict, n_tex_trim_bytes, n_blended_draws, n_blended_smp;
static uint64_t n_tex_evict_total, t_tex_evict_us, n_tex_evict_calls; /* v156 exit-freeze counters */
/* Senran v88 log-only counters (gpu v88 line, cumulative + per-frame over the
 * interval since the last print). No behaviour change: one increment (plus a
 * w*h for fetch area) at each site named below.
 *  FETCH_COPY/PX: FRAGCOLOR copies actually issued in batch_flush_body
 *    (post-coalesce, dropped events excluded; FSR opaque copy excluded as its
 *    event has fetch=0) and their summed rect area in render-scale texels
 *    (after narrowing and coalesce union widening).
 *  FETCH_REQ: FRAGCOLOR copy events created in gfx_gpu_draw (pre-coalesce).
 *  FETCH_COAL: events merged away by fetch_coalesce (REQ-COAL ~= COPY).
 *  SCENE_SEG: scene_pass_run calls (one scene render pass issuing draws:
 *    normal or depthless; mix layer/composite, view, fetch-blit, motion and
 *    clear-only passes excluded). FLUSH: batch command buffers submitted.
 *  VIEW_PASS/BYTES: view_render successes (all views) and destination view
 *    bytes written (TexEntry.bytes, at render scale).
 *  SHADOW_PASS/BYTES: the F32-depth subset of VIEW (from_depth, mode 2:
 *    Senran's shadowMap class). SHADOW_REUSE/BYTES: target_view resolutions
 *    reusing a cached F32-depth view instead of re-rendering it, deduped to
 *    once per view entry per frame (bytes = that view's bytes).
 *  FB_ACC / FB_REJ_*: FRAGCOLOR draws at the fb-blend decision in
 *    gfx_gpu_draw (per draw reaching it, before any async skip/fallback):
 *    accepted to the blend unit, or rejected by first matching reason in
 *    code order -- MODE fetch_mode!=1, OFF RECOMP_GPU_NO_ADDITIVE,
 *    OWNBLEND the draw's own GXM blend func, UNCLASS
 *    usse_fragment_fb_blend()==0 (no finer reason available here),
 *    KEEPF16 LERP_KEEP on TK_F16 needing a copy, KIND colour-type/target-
 *    kind gate, STENCIL LERP_ALL with stencil/depth ops. */
enum { V88_FETCH_COPY, V88_FETCH_PX, V88_FETCH_REQ, V88_FETCH_COAL, V88_SCENE_SEG, V88_FLUSH,
	V88_VIEW_PASS, V88_VIEW_BYTES, V88_SHADOW_PASS, V88_SHADOW_BYTES, V88_SHADOW_REUSE, V88_SHADOW_REUSE_BYTES,
	V88_FB_ACC, V88_FB_REJ_UNCLASS, V88_FB_REJ_OWNBLEND, V88_FB_REJ_KIND, V88_FB_REJ_KEEPF16,
	V88_FB_REJ_STENCIL, V88_FB_REJ_OFF, V88_FB_REJ_MODE, V89_SHADOW_IDENT, V89_SHADOW_IDENT_REJ,
	V90_SHADOW_PIPE_USED, V90_SHADOW_PIPE_FALLBACK,   /* v90: ident passes on the ident pipeline / fell back to general */
	V90_SHADOW_REJ0,   /* + SHADOW_IDENT_REJ_N non-exclusive reject-reason bind counters (shadow_ident.h) */
	V88_N = V90_SHADOW_REJ0 + SHADOW_IDENT_REJ_N };
static uint64_t v88c[V88_N];
static int fetch_dontcare_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_FETCH_DONT_CARE"); v = !(e && *e == '0'); } return v; }
static int tex_trim_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_TEX_BUDGET_TRIM"); v = !(e && *e == '0'); } return v; }
static int rame_census_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_RAME_CENSUS"); v = e && *e && *e != '0'; } return v; }   /* census rame: counter-only; menyalakan pass-count + record-stats supaya satu sesi ramai memberi pass-break + CPU recording split tanpa toggle Diagnostik */
static int record_stats_on(void) { static int v = -1; if (v < 0) { extern int settings_int(const char *, int); const char *e = getenv("RECOMP_RECORD_STATS"); v = e && *e ? *e != '0' : (rame_census_on() || settings_int("diag_hitch", 0) != 0); } return v; }   /* 196+: ikut toggle "Diagnostik hitch" (menu Performance) bila env tidak di-set, supaya rincian pass_ms + merge-cand tercatat di sesi diagnostik tanpa edit launch.txt; RECOMP_RECORD_STATS=0 tetap mematikan */
static uint64_t write_clock;   /* bumps whenever a GPU target or depth surface gets new content: views (see target_view) follow it */
/* Senran v91 bind memo (bind_memo.h): serial bumps at every structural
 * change of the target/depth tables (entry create/repurpose/recreate,
 * depth fmt/type/ms change, target kind switch, render-scale change);
 * only proven non-overlapping descriptors are cached, get_texture
 * freshness still runs per bind. RECOMP_BIND_MEMO=0 restores the v90
 * scan on every bind.
 * vc215-fix stutter (satu variabel, visual identik): scene begin TIDAK
 * lagi menaikkan serial. Log vc215 G85: serial 5741, memo hit 440038
 * scan 277035 -- bump per scene (~2,6 seg/frame) membatalkan memo tiap
 * scene sehingga bind pertama tiap tekstur per scene memindai ulang
 * tabel target/depth (bind_ms G85 3,67 ms/frame). Jawaban negatif
 * hanya bergantung struktur tabel, dan setiap perubahan struktur
 * menaikkan serial di titiknya sendiri (audit di bind_memo.h);
 * pelepasan idle hanya menghilangkan overlap (negatif tetap benar),
 * pembuatan ulang menaikkan serial. Bukti aktivasi log berikut:
 * serial jauh di bawah jumlah scene, scan/frame turun, hit naik. */
static uint64_t bind_serial = 1;
static BindMemoEntry bind_memo_tab[BIND_MEMO_SLOTS];
static uint64_t n_bind_memo_hit, n_bind_memo_scan;
static int bind_memo_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_BIND_MEMO"); v = !(e && *e == '0'); } return v; }
/* serial guest/render gap (serial_gap.h): counters only, 3 clock reads a
 * frame + 1 a submit; RECOMP_SERIAL_GAP=0 turns clocks and log off.
 * State memo below: RECOMP_ISSUE_STATE_MEMO=0 restores unconditional
 * viewport/scissor sets in the mix/sub3d layers. */
static SerialGap serial_gap; static uint64_t n_state_memo_saved;
static int serial_gap_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_SERIAL_GAP"); v = !(e && *e == '0'); } return v; }
static int issue_state_memo_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_ISSUE_STATE_MEMO"); v = !(e && *e == '0'); } return v; }
#ifdef RECOMP_SPIRV_CROSS
#include <spirv_cross/spirv_cross_c.h>
#endif
/* the scene's draws are recorded and submitted together (see "the draw batch" below); anything that
 * reads or rewrites what a recorded draw writes or samples flushes them first */
static void batch_flush(const char *why);
static void build_wait(const int *pending);   /* (the build workers, below: batch_flush waits for the pipelines its draws were recorded with) */
static void vis_complete(int wait); static void vis_download(void); static int vis_pending(void); static int vis_pending_set(void);   /* (the visibility test, with gfx_gpu_draw) */
static SDL_GPUBuffer *qbuf; static SDL_GPUTransferBuffer *qzero;   /* its counters, and zeros to reset them from */
static int batch_flushing;   /* inside batch_flush: it must not run again from anything it calls (view_pipeline_for's eviction) */
/* the fences of the scene command buffers still in flight (every flush submits with one): a ring
 * wrap waits for THESE, never for the whole device. SDL_WaitForGPUIdle froze Unit 13's armory
 * scene: it waits inside SDL's renderer lock while the window thread sits in
 * SDL_WaitAndAcquireGPUSwapchainTexture holding the same lock for a drawable that only the next
 * present can free -- and present was waiting on the renderer lock for this draw. */
static SDL_GPUDevice *gpu(void);
#define RING_FENCES 64
typedef struct { SDL_GPUFence *f; uint32_t vlo, vhi, ilo, ihi, wlo, whi; uint64_t vlap, ilap, wlap; int claimed; } RingFence;   /* claimed: a thread waits on it OUTSIDE gfx_lock (v73 overlap) and alone removes/releases it */   /* the words [lo, hi) of each ring its draws' records occupy, and in which lap of that ring */
static RingFence ring_fences[RING_FENCES]; static int n_ring_fences;
static uint64_t vring_lap, iring_lap, wring_lap;   /* each ring's lap: bumped at its wrap */
extern int gfx_lock_release_all(void); extern void gfx_lock_reacquire_all(int d);   /* gfx_dispatch.c */
static int overlap_throttle_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_OVERLAP_THROTTLE"); v = !e || (*e && *e != '0'); } return v; }
/* Senran v73 overlap: wait until fewer than `limit` scene fences are in flight WITHOUT
 * holding gfx_lock across the fence wait, so the window present and the async draw
 * worker keep recording/submitting while this thread waits (v72: the wait under the
 * lock serialised CPU recording behind GPU completion -- first-submit lag ~15 ms).
 * The oldest unclaimed fence is claimed (stays in the array; cleanup loops skip
 * claimed entries), the lock is fully released, the fence waited on (gpulock poll:
 * safe concurrently), then the lock is reacquired and the entry removed/released by
 * its owner alone. If the oldest is already claimed, another thread is draining:
 * return and let the queue sit briefly over the limit rather than wait twice.
 * RECOMP_OVERLAP_THROTTLE=0 restores the v72 wait-under-lock. */
static void ring_drain_below(int limit, int allow_release) {
	while (n_ring_fences >= limit) {
		if (!allow_release || !overlap_throttle_on() || ring_fences[0].claimed) {
			if (ring_fences[0].claimed) {
				/* v74: never let a claimed oldest defeat the hard cap / array bound:
				 * at RING_FENCES, wait+remove the oldest UNCLAIMED fence under the
				 * lock (waiting the claimed one here would deadlock its owner). */
				if (n_ring_fences < RING_FENCES) return;
				int i = 1; while (i < n_ring_fences && ring_fences[i].claimed) i++;
				if (i == n_ring_fences) return;   /* all claimed: owner drains soon */
				uint64_t t0 = us_now(); SDL_WaitForGPUFences(gpu(), true, &ring_fences[i].f, 1); t_ring_wait += us_now() - t0; n_ring_waits++;
				SDL_ReleaseGPUFence(gpu(), ring_fences[i].f);
				memmove(ring_fences + i, ring_fences + i + 1, sizeof ring_fences[0] * (size_t)(n_ring_fences - i - 1));
				n_ring_fences--; continue;
			}
			uint64_t t0 = us_now(); SDL_WaitForGPUFences(gpu(), true, &ring_fences[0].f, 1); t_ring_wait += us_now() - t0; n_ring_waits++;
			SDL_ReleaseGPUFence(gpu(), ring_fences[0].f);
			memmove(ring_fences, ring_fences + 1, sizeof ring_fences[0] * (size_t)--n_ring_fences);
			continue;
		}
		ring_fences[0].claimed = 1;
		SDL_GPUFence *f = ring_fences[0].f;
		int depth = gfx_lock_release_all();
		if (!depth) {   /* waitstats on: cannot release; wait here, still owner */
			uint64_t t0 = us_now(); SDL_WaitForGPUFences(gpu(), true, &f, 1); t_ring_wait += us_now() - t0; n_ring_waits++;
		} else {
			uint64_t t0 = us_now(); SDL_WaitForGPUFences(gpu(), true, &f, 1); uint64_t dt = us_now() - t0;
			gfx_lock_reacquire_all(depth);
			t_ring_wait += dt; n_ring_waits++;
		}
		for (int i = 0; i < n_ring_fences; i++) if (ring_fences[i].f == f) {
			SDL_ReleaseGPUFence(gpu(), f);
			memmove(ring_fences + i, ring_fences + i + 1, sizeof ring_fences[0] * (size_t)(n_ring_fences - i - 1));
			n_ring_fences--; break;
		}
	}
}
static void ring_drop_completed(void) {
	int k = 0;
	for (int i = 0; i < n_ring_fences; i++) {
		if (!ring_fences[i].claimed && SDL_QueryGPUFence(gpu(), ring_fences[i].f)) SDL_ReleaseGPUFence(gpu(), ring_fences[i].f);
		else ring_fences[k++] = ring_fences[i];
	}
	n_ring_fences = k;
}
static void ring_fence_add(SDL_GPUFence *f, uint32_t vlo, uint32_t vhi, uint32_t ilo, uint32_t ihi, uint32_t wlo, uint32_t whi) {
	if (!f) return;
	ring_drop_completed();   /* drop the completed ones first (claimed ones stay: their owner releases) */
	/* Senran v16 (Vita3K double-buffer principle): cap in-flight scene command buffers so a
	 * saturated 2x scene cannot queue seconds of stale work ahead of present (v14 title 2x:
	 * inflight 28.6, latency 2353 ms). Waiting for the oldest scene fence throttles the guest
	 * to the GPU instead of letting it run ahead; mailbox+2 present is unchanged.
	 * RECOMP_SCENE_QUEUE=0 disables, N caps at N (default 10, about 2-3 frames of scenes). */
	{ static int cap = -1; if (cap < 0) { const char *e = getenv("RECOMP_SCENE_QUEUE"); cap = e ? atoi(e) : 10; if (cap < 0) cap = 0; if (cap > RING_FENCES) cap = RING_FENCES; }
	  if (cap) ring_drain_below(cap, 0);   /* hard cap inside batch_flush: batch state not yet reset, lock stays held */ }
	if (n_ring_fences == RING_FENCES) ring_drain_below(RING_FENCES, 0);
	ring_fences[n_ring_fences++] = (RingFence){ f, vlo, vhi, ilo, ihi, wlo, whi, vring_lap, iring_lap, wring_lap };
}
/* Senran v34: soft scene-queue throttle at the present (frame) boundary. The hard cap above
 * counts flushes, so one number cannot serve both shapes: ingame submits ~2.1 scenes/frame
 * (cap 3 blocked mid-frame under the renderer lock = v32 stutter) while the title submits
 * 1 scene/frame (cap 6 let the guest run 6 frames ahead = v33: present latency 206 ms,
 * window marks 9/s, fence busy inflated to 100% by queue wait). Hard cap 4 keeps ingame
 * unblocked (~2 frames); this soft cap, enforced only after the window present is already
 * submitted, drains the backlog to <N scenes once per frame so the title cannot run ahead.
 * RECOMP_SCENE_QUEUE_SOFT=0 disables (default), N waits while >=N scene fences in flight. */
static void scene_queue_throttle_present(void) {
	static int soft = -1; if (soft < 0) { const char *e = getenv("RECOMP_SCENE_QUEUE_SOFT"); soft = e ? atoi(e) : 0; if (soft < 0) soft = 0; if (soft > RING_FENCES) soft = RING_FENCES; }
	if (!soft || !gpu()) return;
	ring_drop_completed();   /* drop the completed ones first, as ring_fence_add does */
	ring_drain_below(soft, 1);   /* present boundary: batch empty, safe to release the lock across the wait */
}
/* Before the CPU writes words [pos, pos+n) of the vertex (ring 0), index (ring 1) or LDST window (ring 2) ring: wait for the scene
 * command buffers of an EARLIER lap whose records are still there -- the previous lap's draws over that
 * region, three or four frames old and long finished, so this almost never waits. The rule before waited at
 * every wrap for every fence in flight, i.e. for the GPU to finish everything submitted so far, the scenes
 * of the frame being recorded included: 1-37 ms of render-thread stall every few frames at 60 fps (the
 * hitch log's "ring waits"). RECOMP_GPU_RING_WAIT_ALL=1: that rule, for comparison. */
static void ring_wait_region(int ring, uint32_t pos, uint32_t n, int at_wrap) {
	static int all = -1; if (all < 0) all = getenv("RECOMP_GPU_RING_WAIT_ALL") != 0;
	if (all && !at_wrap) return;
	uint64_t lap = ring == 2 ? wring_lap : ring ? iring_lap : vring_lap;
	int k = 0;
	for (int i = 0; i < n_ring_fences; i++) {
		RingFence *r = &ring_fences[i];
		uint64_t rlap = ring == 2 ? r->wlap : ring ? r->ilap : r->vlap; uint32_t lo = ring == 2 ? r->wlo : ring ? r->ilo : r->vlo, hi = ring == 2 ? r->whi : ring ? r->ihi : r->vhi;
		if (all || (rlap < lap && lo < hi && lo < pos + n && hi > pos)) {
			uint64_t t0 = us_now(); SDL_WaitForGPUFences(gpu(), true, &r->f, 1); t_ring_wait += us_now() - t0; n_ring_waits++;
			if (r->claimed) ring_fences[k++] = *r;   /* v73: its owner removes/releases it */
			else SDL_ReleaseGPUFence(gpu(), r->f);
		} else ring_fences[k++] = *r;
	}
	n_ring_fences = k;
}
static void batch_retire(SDL_GPUTexture *tex, const char *why);   /* tex is about to be rewritten or released: pending draws that bind it go first */
static int batch_uses(SDL_GPUTexture *tex);

extern void *window_gpu_device(void);   /* window.c */
extern void *window_handle(void);
extern void window_present(uint32_t base, uint32_t w, uint32_t h, uint32_t pitch);

#ifdef RECOMP_SPIRV_CROSS
/* Metal: SDL_GPU doesn't take SPIR-V there, so cross-compile to MSL once per shader at creation
 * time (build.sh only links spirv-cross on Mac -- Vulkan on Linux/Windows takes our SPIR-V as-is,
 * see make_shader). Returns a malloc'd, NUL-terminated MSL source string (*out_len includes the
 * NUL, matching what SDL_CreateGPUShader's code_size wants for MSL source), or 0 on failure.
 *
 * SDL3's Metal backend binds resources by FIXED slot (see SDL_CreateGPUShader's own doc comment):
 * uniform buffers first, at [[buffer(0..)]], then storage buffers right after; sampled textures
 * at [[texture(0..)]] with samplers at the matching [[sampler(0..)]]. spirv-cross's *default* MSL
 * numbering instead renumbers resources in declaration order AFTER dead-code-eliminating anything
 * unused -- a vertex program that happens not to read its SA uniform buffer (common: plenty of
 * simple vertex shaders only touch PA) gets its uniform buffer dropped from the function signature
 * entirely, which shifts its storage buffer down to [[buffer(0)]] -- but SDL_GPU still binds the
 * storage buffer at [[buffer(1)]] (since it was TOLD this shader has 1 uniform buffer), so the
 * shader reads from the wrong slot. This produced a real, silent bug here: gl_Position computed
 * from garbage, no error anywhere, caught only by bisecting with a hand-written MSL shader (see
 * RECOMP_GPU_DEBUG_FLAT) down to inspecting the actual generated MSL's parameter list. Pinning
 * every resource's MSL index explicitly (ignoring whether spirv-cross would otherwise elide it)
 * fixes this regardless of which resources a given program happens to use. */
static int hitch_log(void);
static uint64_t us_now(void);
static void *spirv_cross_to_msl(const uint32_t *words, uint32_t nwords, int is_fragment, int nsmp, int nsbuf, int nub, size_t *out_len) {   /* nub: uniform buffers (2: a motion variant's, usse_spirv_set_motion) */   /* nsbuf: storage buffers (vertex PA input/LDST windows, or fragment LDST windows) */
	uint64_t tq0 = us_now();
	spvc_context ctx; spvc_context_create(&ctx);
	spvc_parsed_ir ir;
	if (spvc_context_parse_spirv(ctx, words, nwords, &ir) != SPVC_SUCCESS) {
		fprintf(stderr, "    gpu: spirv-cross parse: %s\n", spvc_context_get_last_error_string(ctx)); spvc_context_destroy(ctx); return 0;
	}
	spvc_compiler comp;
	if (spvc_context_create_compiler(ctx, SPVC_BACKEND_MSL, ir, SPVC_CAPTURE_MODE_TAKE_OWNERSHIP, &comp) != SPVC_SUCCESS) {
		fprintf(stderr, "    gpu: spirv-cross create_compiler: %s\n", spvc_context_get_last_error_string(ctx)); spvc_context_destroy(ctx); return 0;
	}
	uint64_t tq1 = us_now();
	spvc_compiler_options opts; spvc_compiler_create_compiler_options(comp, &opts);
	/* MSL 2.3 (the platform stays macOS): framebuffer fetch -- a fragment module's input attachment (fetch mode 2,
	 * see fetch_mode) becomes a `float4 ... [[color(0)]]` input read from tile memory -- is refused by spirv-cross
	 * on macOS below it. The version is part of every shader's generated source: MSL_CACHE_MAGIC bumps with it */
	spvc_compiler_options_set_uint(opts, SPVC_COMPILER_OPTION_MSL_VERSION, SPVC_MAKE_MSL_VERSION(2, 3, 0));
	spvc_compiler_options_set_bool(opts, SPVC_COMPILER_OPTION_MSL_FRAMEBUFFER_FETCH_SUBPASS, SPVC_TRUE);
	spvc_compiler_install_compiler_options(comp, opts);
	SpvExecutionModel stage = is_fragment ? SpvExecutionModelFragment : SpvExecutionModelVertex;
	/* uniform buffer (SA): set 1 (vertex) or 3 (fragment), binding 0 -> MSL buffer 0, always */
	{ spvc_msl_resource_binding_2 b; spvc_msl_resource_binding_init_2(&b);
		b.stage = stage; b.desc_set = is_fragment ? 3 : 1; b.binding = 0; b.count = 1; b.msl_buffer = 0;
		spvc_compiler_msl_add_resource_binding_2(comp, &b); }
	if (nub > 1) {   /* the motion variant's previous-frame SA: set 1, binding 1 -> MSL buffer 1 (SDL's order: the uniform buffers, then the storage buffers) */
		spvc_msl_resource_binding_2 b; spvc_msl_resource_binding_init_2(&b);
		b.stage = stage; b.desc_set = 1; b.binding = 1; b.count = 1; b.msl_buffer = 1;
		spvc_compiler_msl_add_resource_binding_2(comp, &b); }
	for (int k = 0; k < nsbuf; k++) {   /* storage buffers: their stage's sampled-resource set, after its textures -> MSL buffers immediately after the uniform buffers */
		spvc_msl_resource_binding_2 b; spvc_msl_resource_binding_init_2(&b);
		b.stage = stage; b.desc_set = is_fragment ? 2 : 0; b.binding = (unsigned)(nsmp + k); b.count = 1; b.msl_buffer = (unsigned)(nub + k);
		spvc_compiler_msl_add_resource_binding_2(comp, &b);
	}
	for (int i = 0; i < nsmp; i++) {   /* sampled textures: set 2 (vertex: 0), binding i -> MSL texture/sampler i (a fetch-mode-2 module's input attachment is not a resource: no binding) */
		spvc_msl_resource_binding_2 b; spvc_msl_resource_binding_init_2(&b);
		b.stage = stage; b.desc_set = is_fragment ? 2 : 0; b.binding = (unsigned)i; b.count = 1; b.msl_texture = (unsigned)i; b.msl_sampler = (unsigned)i;
		spvc_compiler_msl_add_resource_binding_2(comp, &b);
	}
	const char *src;
	if (spvc_compiler_compile(comp, &src) != SPVC_SUCCESS) {
		fprintf(stderr, "    gpu: spirv-cross compile: %s\n", spvc_context_get_last_error_string(ctx)); spvc_context_destroy(ctx); return 0;
	}
	size_t len = strlen(src);
	uint64_t tq2 = us_now();
	if (hitch_log()) fprintf(stderr, "    gpu hitch:   spirv-cross: %u SPIR-V words -> %zu bytes of MSL: parse+compiler %.2f ms, compile %.2f ms\n", nwords, len, (tq1 - tq0) / 1e3, (tq2 - tq1) / 1e3);
	char *out = malloc(len + 1); memcpy(out, src, len + 1);
	*out_len = len + 1;
	spvc_context_destroy(ctx);
	return out;
}
#endif

#ifdef RECOMP_SPIRV_CROSS
/* ---- the MSL cache (RECOMP_SHADER_CACHE=dir; default "shader_cache" in the working directory, next to
 * settings.ini; 0 = off). spirv-cross's SPIR-V -> MSL translation above costs 1-19 ms per program on this
 * Mac (median 1.4 ms; the game's big fragment programs are 30-57K SPIR-V words -> 100-200 KB of MSL) and
 * runs on the render thread at the program's first draw: entering a Unit 13 level built ~100 shaders (300
 * ms, a visible freeze) and a new effect or enemy mid-level a few more, 2-20 ms each -- a dropped frame or
 * two at 60 fps. Metal's own compile of the MSL is cached by the OS already (0.02-0.1 ms here on a repeat
 * run); this caches the step before it, so a repeat run builds a shader in ~0.1 ms. One file per shader,
 * named by a 64-bit hash of the SPIR-V words and the binding parameters, holding the SPIR-V itself
 * (compared whole on a hit: nothing rests on the hash) and the MSL; a miss translates and writes the file
 * whole, then renames it into place (two game processes may share the directory). The SPIR-V is the key,
 * so a translator change (usse_spirv.c) misses, never mis-hits; a change to the binding scheme in
 * spirv_cross_to_msl must bump MSL_CACHE_MAGIC. */
static uint64_t hash_bytes(const void *p, size_t n);   /* (textures, below) */
static const char *msl_salt(void) { const char *e = getenv("RECOMP_GPU_SALT_MSL"); return e && *e ? e : 0; }   /* (make_shader's measurement: no archive under it) */
#ifdef RECOMP_MTL_ARCHIVE
static int mtl_archive_on;   /* this machine's archive of Metal's compiles is open (mtl_archive.m) */
static uint32_t n_shader_libs, n_view_libs;   /* shaders and view variants made from their kept library */
#endif
static const char *msl_cache_dir(void) {
	static const char *d = (const char *)1;
	if (d == (const char *)1) {
		const char *e = getenv("RECOMP_SHADER_CACHE");
		d = e ? (*e && strcmp(e, "0") ? e : 0) : "shader_cache";
		if (d && mkdir(d, 0755) && errno != EEXIST) { fprintf(stderr, "    gpu: shader cache: cannot create %s (%s): translating every shader\n", d, strerror(errno)); d = 0; }
	}
	return d;
}
typedef struct { char magic[8]; uint32_t nwords, is_fragment, nsmp, nsbuf, msl_len, lib_len; } MslCacheHeader;   /* then the SPIR-V words, then msl_len bytes of MSL (its NUL included), then lib_len bytes of library block (0: none) */
#define MSL_CACHE_MAGIC "VRMSL002"   /* 002: MSL 2.3 + framebuffer-fetch subpasses (spirv_cross_to_msl) */
/* the library block (mtl_archive.m, RECOMP_MTL_ARCHIVE builds): Metal's own compile of the MSL above, from a pipeline this
 * machine made -- "LIB1", u32 entry length, the entry's name, u32 n, n bytes of library. A file without one (older, or
 * from a build without the archive) reads as before */
typedef struct { void *air; size_t n; char entry[64]; } MslLib;
static uint64_t msl_cache_key(const uint32_t *words, uint32_t nwords, int is_fragment, int nsmp, int nsbuf) {
	return hash_bytes(words, 4 * (size_t)nwords) ^ ((uint64_t)(uint32_t)is_fragment << 56) ^ ((uint64_t)(uint32_t)nsmp << 48) ^ ((uint64_t)(uint32_t)nsbuf << 40);
}
static void msl_cache_path(char *path, size_t n, uint64_t key) { snprintf(path, n, "%s/%016llx.msl", msl_cache_dir(), (unsigned long long)key); }
static int msl_lib_read(FILE *f, uint32_t len, MslLib *lib) {   /* (f just past the MSL) */
	uint8_t hd[8]; uint32_t el, n;
	if (len < 12 || fread(hd, 1, 8, f) != 8 || memcmp(hd, "LIB1", 4) || (memcpy(&el, hd + 4, 4), el == 0 || el >= sizeof lib->entry || 12 + el > len)) return 0;
	if (fread(lib->entry, 1, el, f) != el || fread(&n, 4, 1, f) != 1 || 12 + (size_t)el + n != len) return 0;
	lib->entry[el] = 0;
	if (!(lib->air = malloc(n)) || fread(lib->air, 1, n, f) != n) { free(lib->air); lib->air = 0; return 0; }
	lib->n = n;
	return 1;
}
static void *msl_cache_get(uint64_t key, const uint32_t *words, uint32_t nwords, int is_fragment, int nsmp, int nsbuf, size_t *out_len, MslLib *lib) {   /* lib: its library block too, if it has one */
	if (!msl_cache_dir()) return 0;
	char path[1024]; msl_cache_path(path, sizeof path, key);
	FILE *f = fopen(path, "rb"); if (!f) return 0;
	MslCacheHeader h; void *out = 0; uint32_t *w = 0;
	if (fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.magic, MSL_CACHE_MAGIC, 8) && h.nwords == nwords && h.is_fragment == (uint32_t)is_fragment && h.nsmp == (uint32_t)nsmp && h.nsbuf == (uint32_t)nsbuf && h.msl_len > 0 && h.msl_len < (64u << 20)) {
		w = malloc(4 * (size_t)nwords); out = malloc(h.msl_len);
		if (w && out && fread(w, 4, nwords, f) == nwords && !memcmp(w, words, 4 * (size_t)nwords) && fread(out, 1, h.msl_len, f) == h.msl_len && ((char *)out)[h.msl_len - 1] == 0) {
			*out_len = h.msl_len;
			if (lib && h.lib_len && h.lib_len < (64u << 20)) msl_lib_read(f, h.lib_len, lib);
		}
		else { free(out); out = 0; }
	}
	free(w); fclose(f);
	return out;
}
static int msl_cache_put(uint64_t key, const uint32_t *words, uint32_t nwords, int is_fragment, int nsmp, int nsbuf, const void *msl, size_t len) {   /* 1: the file is there */
	if (!msl_cache_dir() || !len) return 0;
	char path[1024], tmp[1100]; msl_cache_path(path, sizeof path, key);
	snprintf(tmp, sizeof tmp, "%s.%d.tmp", path, (int)getpid());
	FILE *f = fopen(tmp, "wb");
	if (!f) { static int said; if (!said++) fprintf(stderr, "    gpu: shader cache: cannot write %s (%s)\n", tmp, strerror(errno)); return 0; }
	MslCacheHeader h = { {0}, nwords, (uint32_t)is_fragment, (uint32_t)nsmp, (uint32_t)nsbuf, (uint32_t)len, 0 }; memcpy(h.magic, MSL_CACHE_MAGIC, 8);
	int ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(words, 4, nwords, f) == nwords && fwrite(msl, 1, len, f) == len;
	ok = !fclose(f) && ok;
	if (!ok || rename(tmp, path)) { unlink(tmp); return 0; }
	return 1;
}
#ifdef RECOMP_MTL_ARCHIVE
/* libraries of MSL the renderer writes itself (the view variants: hundreds, made as the game reads its targets in new
 * ways): <shader cache>/metal_text/<key>.lib, an .msl file's library block alone, by a hash of the text and its entry
 * (TEXT_KEY set, which mtl_archive.m hands back to msl_lib_store) */
#define TEXT_KEY (1ull << 63)
static uint64_t text_key(const char *msl, const char *entry) {
	uint64_t h = 1469598103934665603ULL;
	for (const char *p = msl; *p; p++) { h ^= (uint8_t)*p; h *= 1099511628211ULL; }
	h ^= 0xff; h *= 1099511628211ULL;
	for (const char *p = entry; *p; p++) { h ^= (uint8_t)*p; h *= 1099511628211ULL; }
	return h | TEXT_KEY;
}
static void text_lib_path(char *path, size_t n, uint64_t key) { snprintf(path, n, "%s/metal_text/%016llx.lib", msl_cache_dir(), (unsigned long long)key); }
static int text_lib_get(uint64_t key, MslLib *lib) {
	if (!msl_cache_dir()) return 0;
	char path[1024]; text_lib_path(path, sizeof path, key);
	FILE *f = fopen(path, "rb"); if (!f) return 0;
	fseek(f, 0, SEEK_END); const long len = ftell(f); fseek(f, 0, SEEK_SET);
	const int ok = len > 12 && len < (64L << 20) && msl_lib_read(f, (uint32_t)len, lib);
	fclose(f);
	return ok;
}
/* mtl_archive.m: a shader's library, from a pipeline this machine made, into its file (rewritten whole, then renamed into
 * place: another game process may be reading it) */
static void msl_lib_store(uint64_t key, int is_fragment, const char *entry, const void *air, size_t n) {
	char path[1024], tmp[1100];
	if (key & TEXT_KEY) {   /* (a view variant's: a file of its own) */
		char dir[1024]; snprintf(dir, sizeof dir, "%s/metal_text", msl_cache_dir()); mkdir(dir, 0755);
		text_lib_path(path, sizeof path, key); snprintf(tmp, sizeof tmp, "%s.%d.tmp", path, (int)getpid());
		const uint32_t el = (uint32_t)strlen(entry), an = (uint32_t)n;
		FILE *f = el && el < 64 && n < (64u << 20) ? fopen(tmp, "wb") : 0; if (!f) return;
		int ok = fwrite("LIB1", 1, 4, f) == 4 && fwrite(&el, 4, 1, f) == 1 && fwrite(entry, 1, el, f) == el && fwrite(&an, 4, 1, f) == 1 && fwrite(air, 1, n, f) == n;
		ok = !fclose(f) && ok;
		if (!ok || rename(tmp, path)) unlink(tmp);
		(void)is_fragment; return;
	}
	msl_cache_path(path, sizeof path, key);
	FILE *f = fopen(path, "rb"); if (!f) return;
	MslCacheHeader h; uint8_t *body = 0; size_t bl = 0;
	if (fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.magic, MSL_CACHE_MAGIC, 8) && h.is_fragment == (uint32_t)is_fragment && h.msl_len > 0 && h.msl_len < (64u << 20) && h.nwords < (16u << 20)) {
		bl = 4 * (size_t)h.nwords + h.msl_len;
		if ((body = malloc(bl)) && fread(body, 1, bl, f) != bl) { free(body); body = 0; }
	}
	fclose(f);
	const uint32_t el = (uint32_t)strlen(entry), an = (uint32_t)n;
	if (!body || !el || el >= 64 || n >= (64u << 20)) { free(body); return; }
	h.lib_len = 12 + el + an;
	snprintf(tmp, sizeof tmp, "%s.%d.lib.tmp", path, (int)getpid());
	if (!(f = fopen(tmp, "wb"))) { free(body); return; }
	int ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(body, 1, bl, f) == bl && fwrite("LIB1", 1, 4, f) == 4 && fwrite(&el, 4, 1, f) == 1 && fwrite(entry, 1, el, f) == el && fwrite(&an, 4, 1, f) == 1 && fwrite(air, 1, n, f) == n;
	ok = !fclose(f) && ok;
	if (!ok || rename(tmp, path)) unlink(tmp);
	free(body);
}
#endif
#endif
static SDL_GPUDevice *gpu(void) { return (SDL_GPUDevice *)window_gpu_device(); }

/* On stock Adreno 650 Vulkan, the alpha-preserving blend shortcut on an
 * RGBA16F target loses the destination RGB. Keep the shader's framebuffer read. */
static int keep_alpha_blend_needs_copy(void) {
#ifdef __ANDROID__
	static int needs_copy = -1;
	if (needs_copy < 0) {
		SDL_GPUDevice *device = gpu();
		const char *driver = SDL_GetGPUDeviceDriver(device);
		const char *name = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(device), SDL_PROP_GPU_DEVICE_NAME_STRING, "");
		needs_copy = driver && !strcmp(driver, "vulkan") && !strcmp(name, "Adreno (TM) 650");
	}
	return needs_copy;
#else
	return 0;
#endif
}

/* the GPU device (window.c, gfxreplay.c): SDL picks the backend. Vulkan is asked for fragmentStoresAndAtomics as well (the
 * visibility tests count in a buffer from a fragment shader, which SDL_GPU otherwise binds for reading only; Metal writes it as
 * it is), and for robustBufferAccess: a shader reading past the end of a buffer gets zeros instead of a GPU fault. Metal shrugs
 * such reads off; on the RTX laptop under Windows two sessions ended with the driver resetting the GPU (nvlddmkm event 153,
 * VK_ERROR_DEVICE_LOST: Killzone crashed, Unit 13 froze, 2026-10-23). A device without the features is made without them,
 * the tests then off. */
static int vk_fragment_stores;   /* a Vulkan device with fragmentStoresAndAtomics */
/* ANDROID-PERF-07: 1 on a device without depthClamp (Arm Mali-G52): every pipeline then clips in depth, where
 * enable_depth_clip = false would ask the driver for a clamp it doesn't have (SDL checks that only in debug mode). All of
 * Nativ's pipelines go through this -- Dear ImGui's too (build.py renames its call) */
static int vk_depth_clip;
static uint32_t vk_vendor_id;   /* the device's, from the Android probe below; 0: unknown, and on desktop (tex_caps.h) */
static char vk_device_name[256];   /* v156: GPU sebenarnya untuk marker fallback driver */
SDL_GPUGraphicsPipeline *gfx_pipeline_create(SDL_GPUDevice *device, const SDL_GPUGraphicsPipelineCreateInfo *info) {
	SDL_GPUGraphicsPipelineCreateInfo ci = *info;
	if (vk_depth_clip) ci.rasterizer_state.enable_depth_clip = true;
	return SDL_CreateGPUGraphicsPipeline(device, &ci);
}
#ifdef __ANDROID__
/* v156 driver recommendation per GPU actually reported. malisx2's supported list
 * (bmdhacks/malisx2): v7 G31/G51/G52/G76 (Vulkan 1.1), v9 G57/G68/G77/G78/G78AE,
 * v10 G310/G510/G610/G710, v11 G615/G715, v12 G620/G720 (Vulkan 1.3). Exact token
 * match so G52 does not inherit a G57 recommendation and G715 != G71. */
static int gpu_name_token(const char *name, const char *token) {
	size_t n = strlen(token);
	for (const char *p = name; (p = strstr(p, token)) != 0; p++)
		if (!isdigit((unsigned char)p[n])) return 1;
	return 0;
}
static const char *driver_recommendation(uint32_t vendor, const char *name) {
	static const char *malisx2[] = { "G31", "G51", "G52", "G76", "G57", "G68", "G77", "G78AE", "G78",
	                                 "G310", "G510", "G610", "G710", "G615", "G715", "G620", "G720" };
	if (vendor == 0x13B5 || strstr(name, "Mali") || strstr(name, "Immortalis")) {
		for (size_t i = 0; i < sizeof malisx2 / sizeof *malisx2; i++)
			if (gpu_name_token(name, malisx2[i]))
				return "driver sistem aman; malisx2 mendukung GPU ini (bisa dicoba, fallback proses baru); PanVK eksperimental";
		return "driver sistem; malisx2 tidak mendukung GPU ini; PanVK hanya bila build-nya mendukung GPU ini";
	}
	if (vendor == 0x5143 || strstr(name, "Adreno"))
		return "driver sistem aman; Turnip bisa dicoba untuk Adreno yang didukung build-nya (fallback proses baru)";
	if (vendor == 0x144D || vendor == 0x1002 || strstr(name, "Xclipse"))
		return "driver sistem; RADV eksperimental hanya bila build-nya mendukung GPU ini";
	return "driver sistem";
}
/* what the device offers (vk_caps.h): SDL_GPU doesn't tell, so a throwaway Vulkan 1.1 instance asks, through the same
 * loader SDL will use (a custom driver's included) */
static void vk_caps_probe(VkCapsInfo *c) {
	memset(c, 0, sizeof *c);
	if (!SDL_Vulkan_LoadLibrary(NULL)) { fprintf(stderr, "    gpu: Vulkan capability probe: %s\n", SDL_GetError()); return; }
	PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
	PFN_vkCreateInstance create = gipa ? (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance") : 0;
	VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_1 };
	VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
	VkInstance inst = VK_NULL_HANDLE;
	VkResult r = create ? create(&ici, NULL, &inst) : VK_ERROR_INITIALIZATION_FAILED;
	if (r != VK_SUCCESS) { fprintf(stderr, "    gpu: Vulkan capability probe: no Vulkan 1.1 instance (VkResult %d)\n", (int)r); SDL_Vulkan_UnloadLibrary(); return; }
#define VKFN(n) PFN_##n n = (PFN_##n)gipa(inst, #n)
	VKFN(vkDestroyInstance); VKFN(vkEnumeratePhysicalDevices); VKFN(vkGetPhysicalDeviceProperties); VKFN(vkGetPhysicalDeviceFeatures); VKFN(vkEnumerateDeviceExtensionProperties);
	VKFN(vkGetPhysicalDeviceProperties2); VKFN(vkGetPhysicalDeviceFeatures2); VKFN(vkGetPhysicalDeviceMemoryProperties);
#undef VKFN
	VkPhysicalDevice dev = VK_NULL_HANDLE; uint32_t ndev = 1;   /* (the first: a phone has one) */
	r = vkEnumeratePhysicalDevices(inst, &ndev, &dev);
	if ((r == VK_SUCCESS || r == VK_INCOMPLETE) && ndev) {
		VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(dev, &pp);
		VkPhysicalDeviceFeatures f; vkGetPhysicalDeviceFeatures(dev, &f);
		_Static_assert(sizeof f == sizeof c->features, "VkPhysicalDeviceFeatures");
		memcpy(c->features, &f, sizeof f);
		c->vendor_id = pp.vendorID;
		snprintf(vk_device_name, sizeof vk_device_name, "%s", pp.deviceName);
		/* v156: driver aktif + rekomendasi per GPU sebenarnya (v146 salah
		 * konteks: semua Mali-G5x ditulis rekomendasi Mali-G57, dan baris
		 * "perf patch aktif" dibuang bersama revert baseline v156). */
		fprintf(stderr, "    gpu: driver probe device=\"%s\" vendor=0x%x driverVersion=0x%x api=%u.%u.%u type=%d (v156)\n",
		        pp.deviceName, pp.vendorID, pp.driverVersion,
		        VK_VERSION_MAJOR(pp.apiVersion), VK_VERSION_MINOR(pp.apiVersion), VK_VERSION_PATCH(pp.apiVersion),
		        (int)pp.deviceType);
		fprintf(stderr, "    gpu: driver rekomendasi %s: %s (v156)\n",
		        pp.deviceName, driver_recommendation(pp.vendorID, pp.deviceName));
		{ /* instance extensions SDL's WSI path needs, through this loader */
		  PFN_vkEnumerateInstanceExtensionProperties iep =
		      (PFN_vkEnumerateInstanceExtensionProperties)gipa(NULL, "vkEnumerateInstanceExtensionProperties");
		  uint32_t ni = 0; int surface = 0, android_surface = 0, props2 = 0;
		  if (iep && iep(NULL, &ni, NULL) == VK_SUCCESS && ni) {
			VkExtensionProperties *ie = malloc(ni * sizeof *ie);
			if (ie && iep(NULL, &ni, ie) == VK_SUCCESS)
				for (uint32_t i = 0; i < ni; i++) {
					if (!strcmp(ie[i].extensionName, "VK_KHR_surface")) surface = 1;
					if (!strcmp(ie[i].extensionName, "VK_KHR_android_surface")) android_surface = 1;
					if (!strcmp(ie[i].extensionName, "VK_KHR_get_physical_device_properties2")) props2 = 1;
				}
			free(ie);
		  }
		  fprintf(stderr, "    gpu: instance extensions v156: surface %d android_surface %d get_physical_device_properties2 %d (count %u)\n",
		          surface, android_surface, props2, ni);
		}
		c->api_version = pp.apiVersion; c->max_bound_descriptor_sets = pp.limits.maxBoundDescriptorSets;
		uint32_t next = 0; vkEnumerateDeviceExtensionProperties(dev, NULL, &next, NULL);
		VkExtensionProperties *ext = next ? malloc(next * sizeof *ext) : 0;
		int bda_ext = 0, ext_mem = 0, ahb_ext = 0, raster_order = 0, eds = 0, vids = 0, pccc = 0, gpl = 0, usl_ext = 0, ext_mem_fd = 0, driver_props_ext = 0;
		if (ext && vkEnumerateDeviceExtensionProperties(dev, NULL, &next, ext) == VK_SUCCESS) {
			for (uint32_t i = 0; i < next; i++) {
				if (!strcmp(ext[i].extensionName, "VK_KHR_swapchain")) c->has_swapchain = 1;
				if (!strcmp(ext[i].extensionName, "VK_KHR_maintenance1")) c->has_maintenance1 = 1;
				if (!strcmp(ext[i].extensionName, "VK_KHR_buffer_device_address") || !strcmp(ext[i].extensionName, "VK_EXT_buffer_device_address")) bda_ext = 1;
				if (!strcmp(ext[i].extensionName, "VK_KHR_external_memory")) ext_mem = 1;
				if (!strcmp(ext[i].extensionName, "VK_ANDROID_external_memory_android_hardware_buffer")) ahb_ext = 1;
				if (!strcmp(ext[i].extensionName, "VK_KHR_uniform_buffer_standard_layout")) usl_ext = 1;
				if (!strcmp(ext[i].extensionName, "VK_KHR_external_memory_fd")) ext_mem_fd = 1;
				if (!strcmp(ext[i].extensionName, "VK_EXT_rasterization_order_attachment_access") || !strcmp(ext[i].extensionName, "VK_ARM_rasterization_order_attachment_access")) raster_order = 1;
				if (!strcmp(ext[i].extensionName, "VK_EXT_extended_dynamic_state")) eds = 1;
				if (!strcmp(ext[i].extensionName, "VK_EXT_vertex_input_dynamic_state")) vids = 1;
				if (!strcmp(ext[i].extensionName, "VK_EXT_pipeline_creation_cache_control")) pccc = 1;
				if (!strcmp(ext[i].extensionName, "VK_EXT_graphics_pipeline_library")) gpl = 1;
				if (!strcmp(ext[i].extensionName, "VK_KHR_driver_properties")) driver_props_ext = 1;
			}
			c->known = 1;
		}
		free(ext);
		{ /* v156 akar penolakan SDL: conformanceVersion driver kustom.
		   * malisx2/PanVK melaporkan 0.0.0.0; SDL lama menolaknya di
		   * GetDeviceRank walau semua fitur lengkap. Patch SDL 0002
		   * menerimanya dengan ranking di bawah driver conformant. */
		  if (driver_props_ext && vkGetPhysicalDeviceProperties2) {
			struct { uint32_t sType; void *pNext; uint32_t driverID; char driverName[256]; char driverInfo[256];
			         uint8_t conformance[4]; } dp = { 1000196000u, 0, 0, "", "", {0, 0, 0, 0} };
			struct { uint32_t sType; void *pNext; VkPhysicalDeviceProperties props; } p2 =
			    { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &dp, {0} };
			vkGetPhysicalDeviceProperties2(dev, (VkPhysicalDeviceProperties2 *)&p2);
			fprintf(stderr, "    gpu: driver properties v156: id=%u name=\"%s\" info=\"%s\" conformance=%u.%u.%u.%u%s\n",
			        dp.driverID, dp.driverName, dp.driverInfo,
			        dp.conformance[0], dp.conformance[1], dp.conformance[2], dp.conformance[3],
			        dp.conformance[0] < 1 ? " (non-conformant: diterima patch SDL v156, ranking bawah)" : "");
		  } else fprintf(stderr, "    gpu: driver properties v156: VK_KHR_driver_properties %d (SDL menganggap conformant)\n", driver_props_ext);
		  PFN_vkGetPhysicalDeviceFormatProperties gfp =
		      (PFN_vkGetPhysicalDeviceFormatProperties)gipa(inst, "vkGetPhysicalDeviceFormatProperties");
		  if (gfp) {
			struct { VkFormat format; const char *name; VkFormatFeatureFlags need; } fmts[] = {
				{ VK_FORMAT_D24_UNORM_S8_UINT, "D24_UNORM_S8", VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT },
				{ VK_FORMAT_D32_SFLOAT_S8_UINT, "D32_SFLOAT_S8", VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT },
				{ VK_FORMAT_R8G8B8A8_UNORM, "RGBA8", VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT },
				{ VK_FORMAT_B8G8R8A8_UNORM, "BGRA8", VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT },
			};
			for (size_t i = 0; i < sizeof fmts / sizeof *fmts; i++) {
				VkFormatProperties fp; gfp(dev, fmts[i].format, &fp);
				fprintf(stderr, "    gpu: format v156 %s optimal=0x%x usable %d\n", fmts[i].name,
				        fp.optimalTilingFeatures, (fp.optimalTilingFeatures & fmts[i].need) == fmts[i].need);
			}
		  }
		  fprintf(stderr, "    gpu: descriptor limits v156: maxBoundDescriptorSets %u maxPerStageDescriptorSamplers %u maxPerStageDescriptorUniformBuffers %u maxPerStageDescriptorStorageBuffers %u maxDescriptorSetSamplers %u\n",
		          pp.limits.maxBoundDescriptorSets, pp.limits.maxPerStageDescriptorSamplers,
		          pp.limits.maxPerStageDescriptorUniformBuffers, pp.limits.maxPerStageDescriptorStorageBuffers,
		          pp.limits.maxDescriptorSetSamplers);
		}
		/* Senran v8 BDA probe (Vita3K-study candidate 1): could a one-copy LDST/vbuf arena
		 * work here at all? Log what the device offers; the arena itself needs raw-Vulkan
		 * buffer creation SDL_GPU does not expose (its buffers are opaque, no device
		 * address, no external-memory import), so this decides a future renderer change,
		 * not this build's path. Features via properties2 when the loader has it. */
		{ int bda_feat = -1, usl_feat = -1;
		  if (vkGetPhysicalDeviceFeatures2) {
			/* v99 stage 0 correction: feature structs go through
			 * vkGetPhysicalDeviceFeatures2, NOT Properties2 (the v8 probe's bug:
			 * BDA read 0 on Mali-G57 while Vita3K Double Buffer/BDA was active).
			 * sTypes: 1000257000 BUFFER_DEVICE_ADDRESS_FEATURES_KHR (first
			 * VkBool32 = bufferDeviceAddress), 1000083000
			 * UNIFORM_BUFFER_STANDARD_LAYOUT_FEATURES_KHR (first = the feature),
			 * 1000282000 VULKAN_1_2_FEATURES. */
			struct { uint32_t sType; void *pNext; uint32_t f[16]; } bda = { 1000257000u, 0, {0} };
			struct { uint32_t sType; void *pNext; uint32_t f[4]; } usl = { 1000083000u, &bda, {0} };
			struct { uint32_t sType; void *pNext; uint32_t f[64]; } v12 = { 1000282000u, &usl, {0} };
			struct { uint32_t sType; void *pNext; VkPhysicalDeviceFeatures feats; } f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v12, {0} };
			vkGetPhysicalDeviceFeatures2(dev, (VkPhysicalDeviceFeatures2 *)&f2);
			bda_feat = (int)bda.f[0];
			usl_feat = (int)usl.f[0];
		  }
		  char mem[256] = ""; size_t mn = 0;
		  if (vkGetPhysicalDeviceMemoryProperties) {
			VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(dev, &mp);
			for (uint32_t i = 0; i < mp.memoryTypeCount && mn < sizeof mem - 24; i++) {
				uint32_t fl = mp.memoryTypes[i].propertyFlags;
				mn += (size_t)snprintf(mem + mn, sizeof mem - mn, "%s%u(h%u):%s%s%s%s", i ? " " : "", i, mp.memoryTypes[i].heapIndex,
					fl & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT ? "dev" : "-",
					fl & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT ? "+vis" : "",
					fl & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT ? "+coh" : "",
					fl & VK_MEMORY_PROPERTY_HOST_CACHED_BIT ? "+cache" : "");
			}
		  }
		  fprintf(stderr, "    gpu: BDA probe v99: buffer_device_address ext %d feature %d, uniform_buffer_standard_layout ext %d feature %d, external_memory %d external_memory_fd %d AHardwareBuffer %d, rasterization_order_attachment_access %d, EDS %d, VIDS %d, PCCC %d, GPL %d; memory types [%s]\n",
		          bda_ext, bda_feat, usl_ext, usl_feat, ext_mem, ext_mem_fd, ahb_ext, raster_order, eds, vids, pccc, gpl, mem);
		}
		/* Senran v88 CAS quad tap-sharing needs subgroup quad ops in fragment
		 * (VK_SUBGROUP_FEATURE_QUAD_BIT in supportedOperations, fragment stage);
		 * no feature bit to enable in Vulkan 1.1 -- it is a property. Probe it
		 * here, before post.c first reads RECOMP_CAS_QUAD, and force the
		 * kill-switch off where unsupported so CAS stays on the v87 9-tap path. */
		{ int quad_frag = -1;
		  if (vkGetPhysicalDeviceProperties2) {
			struct { uint32_t sType; void *pNext; uint32_t subgroupSize, supportedStages, supportedOperations, quadAll; } sg = { 1000094000u, 0, 0, 0, 0, 0 };   /* PHYSICAL_DEVICE_SUBGROUP_PROPERTIES */
			struct { uint32_t sType; void *pNext; VkPhysicalDeviceProperties props; } p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &sg, {0} };
			vkGetPhysicalDeviceProperties2(dev, (VkPhysicalDeviceProperties2 *)&p2);
			quad_frag = (sg.supportedStages & 0x10u) && (sg.supportedOperations & 0x80u) ? 1 : 0;   /* FRAGMENT stage, QUAD op */
			fprintf(stderr, "    gpu: subgroup probe: size %u stages 0x%x ops 0x%x quad-fragment %d\n", sg.subgroupSize, sg.supportedStages, sg.supportedOperations, quad_frag);
		  }
		  if (quad_frag == 0) { setenv("RECOMP_CAS_QUAD", "0", 1); fprintf(stderr, "    gpu: subgroup quad unsupported in fragment: RECOMP_CAS_QUAD forced 0 (CAS v87 path)\n"); }
		}
		fprintf(stderr, "    gpu: Vulkan %u.%u.%u on %s (vendor 0x%x, driver 0x%x): maxBoundDescriptorSets %u, depthClamp %u, shaderClipDistance %u (unused), fragmentStoresAndAtomics %u\n",
		        VK_API_VERSION_MAJOR(pp.apiVersion), VK_API_VERSION_MINOR(pp.apiVersion), VK_API_VERSION_PATCH(pp.apiVersion), pp.deviceName, pp.vendorID, pp.driverVersion,
		        pp.limits.maxBoundDescriptorSets, (unsigned)f.depthClamp, (unsigned)f.shaderClipDistance, (unsigned)f.fragmentStoresAndAtomics);
		/* v112 PanVK diagnosis: every input SDL_GPU IsDeviceSuitable checks */
		fprintf(stderr, "    gpu: SDL suitability v112: robustBufferAccess %u independentBlend %u sampleRateShading %u imageCubeArray %u samplerAnisotropy %u drawIndirectFirstInstance %u depthClamp %u shaderClipDistance %u fragmentStoresAndAtomics %u swapchain %d maintenance1 %d maxBoundDescriptorSets %u\n",
		        (unsigned)f.robustBufferAccess, (unsigned)f.independentBlend, (unsigned)f.sampleRateShading,
		        (unsigned)f.imageCubeArray, (unsigned)f.samplerAnisotropy, (unsigned)f.drawIndirectFirstInstance,
		        (unsigned)f.depthClamp, (unsigned)f.shaderClipDistance, (unsigned)f.fragmentStoresAndAtomics,
		        c->has_swapchain, c->has_maintenance1, pp.limits.maxBoundDescriptorSets);
		{ PFN_vkGetPhysicalDeviceQueueFamilyProperties qfp =
		      (PFN_vkGetPhysicalDeviceQueueFamilyProperties)gipa(inst, "vkGetPhysicalDeviceQueueFamilyProperties");
		  uint32_t nq = 0; if (qfp) qfp(dev, &nq, NULL);
		  VkQueueFamilyProperties *qf = nq ? malloc(nq * sizeof *qf) : 0;
		  if (qf && qfp) { qfp(dev, &nq, qf);
		    for (uint32_t qi = 0; qi < nq; qi++)
		      fprintf(stderr, "    gpu: queue family %u flags 0x%x count %u (graphics %d compute %d transfer %d present-sdl %d)\n",
		              qi, qf[qi].queueFlags, qf[qi].queueCount,
		              !!(qf[qi].queueFlags & VK_QUEUE_GRAPHICS_BIT),
		              !!(qf[qi].queueFlags & VK_QUEUE_COMPUTE_BIT),
		              !!(qf[qi].queueFlags & VK_QUEUE_TRANSFER_BIT),
		              SDL_Vulkan_GetPresentationSupport(inst, dev, qi) ? 1 : 0);
		  }
		  free(qf);
		}
	} else fprintf(stderr, "    gpu: Vulkan capability probe: no physical device (VkResult %d)\n", (int)r);
	vkDestroyInstance(inst, NULL);
	SDL_Vulkan_UnloadLibrary();
}
/* SDL's default requirements this device is spared: Nativ's shaders declare no ClipDistance, and depth clamping only
 * where the device has it (gfx_pipeline_create) */
static void android_gpu_features(SDL_PropertiesID p, const VkCapsPlan *plan) {
	SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, false);
	SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN, plan->depth_clamp != 0);
	/* v112 PanVK negotiation: SDL opt-outs follow the probe; stock unchanged */
	SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN, plan->anisotropy != 0);
	SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN, plan->draw_indirect_first != 0);
}
#endif
/* ANDROID-PERF-03: the file SDL's Vulkan backend keeps its VkPipelineCache in (the driver's compiled pipelines across
 * sessions: Adreno's driver has no disk cache of its own). Nativ's SDL patch, runtime/platform/sdl-patches, loads it with
 * its header checked and saves it atomically; a stock SDL ignores the property. RECOMP_VK_PIPELINE_CACHE=<file>, =0 none;
 * default shader_cache/vulkan_pipelines.bin (RECOMP_SHADER_CACHE's folder: the app's data folder on Android) */
static char vk_pcache_path[1100];   /* Senran v36: for the periodic memory log */
static int vk_pcache_file(char *out, size_t n) {
	const char *e = getenv("RECOMP_VK_PIPELINE_CACHE"), *d;
	if (e && *e) { if (!strcmp(e, "0")) return 0; snprintf(out, n, "%s", e); }
	else {
		e = getenv("RECOMP_SHADER_CACHE"); d = e ? (*e && strcmp(e, "0") ? e : 0) : "shader_cache";   /* (msl_cache_dir's rule: that one is Metal-only) */
		if (!d || (mkdir(d, 0755) && errno != EEXIST)) return 0;
		snprintf(out, n, "%s/vulkan_pipelines.bin", d);
	}
	/* Senran v36 (crash v35 after ~957 s with bad_alloc: the cache file only grew,
	 * 8.97 -> 9.33 MB in one session, and SDL loads it whole): bound it. Over the cap
	 * (default 12 MiB, RECOMP_VK_PIPELINE_CACHE_MAX_MB, <=0 = unbounded) the file is
	 * rotated to <file>.old (one generation kept, replacing any older) before SDL
	 * loads it, so this session starts a fresh cache and recompiles what it needs.
	 * Rotation happens once at device creation, never mid-session. */
	snprintf(vk_pcache_path, sizeof vk_pcache_path, "%s", out);
	{ const char *m = getenv("RECOMP_VK_PIPELINE_CACHE_MAX_MB");
	  long max_mb = m && *m ? atol(m) : 12;
	  struct stat st;
	  if (max_mb > 0 && !stat(out, &st) && st.st_size > (off_t)max_mb * 1024 * 1024) {
		char old[1112]; snprintf(old, sizeof old, "%s.old", out);
		unlink(old);
		if (!rename(out, old)) fprintf(stderr, "    gpu: pipeline cache %s is %.2f MB over the %ld MiB cap: rotated to .old, starting fresh\n", out, st.st_size / 1048576.0, max_mb);
		else fprintf(stderr, "    gpu: pipeline cache %s is %.2f MB over the %ld MiB cap but rotation failed (%s): keeping it\n", out, st.st_size / 1048576.0, max_mb, strerror(errno));
	  } else if (!stat(out, &st)) fprintf(stderr, "    gpu: pipeline cache %s %.2f MB (cap %ld MiB)\n", out, st.st_size / 1048576.0, max_mb);
	}
	return 1;
}
static SDL_GPUDevice *create_gpu_device(void) {
	SDL_GPUDevice *d = 0;
#ifdef __ANDROID__
	VkCapsInfo caps; VkCapsPlan plan; vk_caps_probe(&caps); vk_caps_plan(&caps, &plan);
	vk_depth_clip = !plan.depth_clamp;
	vk_vendor_id = caps.vendor_id;
	if (plan.relaxed[0]) fprintf(stderr, "    gpu: relaxed optional Vulkan requirements v112: %s\n", plan.relaxed);
	if (plan.missing[0]) fprintf(stderr, "    gpu: ERROR: this GPU's Vulkan driver lacks what the renderer needs (no SDL opt-out): %s\n", plan.missing);
	if (vk_depth_clip) fprintf(stderr, "    gpu: no depthClamp on this GPU: geometry outside the depth range is clipped, not clamped (parts of a scene may be missing)\n");
#endif
#ifndef __APPLE__   /* (on Apple, Metal: SDL could otherwise find MoltenVK) */
	if (!getenv("SDL_GPU_DRIVER") || !strcmp(getenv("SDL_GPU_DRIVER"), "vulkan")) {
		uint32_t vk10[55] = {0}; vk10[0] = 1; vk10[26] = 1;   /* VkPhysicalDeviceFeatures, 55 VkBool32 in the spec's order: [0] robustBufferAccess, [26] fragmentStoresAndAtomics */
		SDL_GPUVulkanOptions vo = {0}; vo.vulkan_api_version = 1u << 22; vo.vulkan_10_physical_device_features = vk10;   /* (VK_MAKE_VERSION(1, 0, 0): SDL's own default) */
#ifdef __ANDROID__
		vo.vulkan_api_version |= 1u << 12;   /* Vulkan 1.1 supports the renderer's SPIR-V 1.3 */
		vk10[VKCAPS_ROBUST_BUFFER_ACCESS] = (uint32_t)plan.robust;   /* v112: only ask when reported */
		vk10[VKCAPS_FRAGMENT_STORES_AND_ATOMICS] = (uint32_t)plan.fragment_stores;
#endif
		SDL_PropertiesID p = SDL_CreateProperties();
		SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
		SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, getenv("RECOMP_GPU_DEBUG_SDL") != 0);   /* (off, as SDL_CreateGPUDevice's was; RECOMP_GPU_DEBUG_SDL=1: SDL's checks -- they stop at an integer-format texture made for sampling, the stencil preload's) */
		SDL_SetStringProperty(p, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
		{ const char *lp = getenv("RECOMP_GPU_LOW_POWER"); if (lp && *lp && *lp != '0') SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_PREFERLOWPOWER_BOOLEAN, true); }   /* (RECOMP_GPU_LOW_POWER=1: SDL picks an integrated GPU where there's one beside a discrete one: a laptop's Radeon, for testing) */
		SDL_SetPointerProperty(p, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_OPTIONS_POINTER, &vo);
#ifdef __ANDROID__
		android_gpu_features(p, &plan);
#endif
		{ char pc[1100]; if (vk_pcache_file(pc, sizeof pc)) SDL_SetStringProperty(p, "SDL.gpu.device.create.vulkan.pipeline_cache_file", pc); }
		d = SDL_CreateGPUDeviceWithProperties(p);
		if (!d) fprintf(stderr, "    gpu: Vulkan device with robustBufferAccess and fragmentStoresAndAtomics failed: %s\n", SDL_GetError());
		SDL_DestroyProperties(p);
		vk_fragment_stores = d != 0 && vk10[26];   /* [26] fragmentStoresAndAtomics */
	}
#endif
#ifdef __APPLE__
	if (!d) d = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_METALLIB, false, 0);   /* (METALLIB: a shader's library from this machine's archive, mtl_archive.m) */
#elif defined(__ANDROID__)
	if (!d) {   /* without the Vulkan options above, but still without the features this GPU lacks (SDL_CreateGPUDevice would require them) */
		SDL_PropertiesID p = SDL_CreateProperties();
		SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
		SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false);
		android_gpu_features(p, &plan);
		d = SDL_CreateGPUDeviceWithProperties(p);
		SDL_DestroyProperties(p);
	}
#else
	if (!d) d = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL, false, 0);
#endif
	if (!d) fprintf(stderr, "    gpu: SDL default device creation failed: %s\n", SDL_GetError());
	return d;
}

void *gfx_gpu_create_device(void) {
#ifdef __ANDROID__
	const char *loader = getenv("NATIV_CUSTOM_VULKAN") ? getenv("SDL_VULKAN_LIBRARY") : NULL;
	if (loader) SDL_SetHintWithPriority(SDL_HINT_VULKAN_LIBRARY, loader, SDL_HINT_OVERRIDE);
	/* SDL reports per-device Vulkan rejection reasons at verbose priority in logcat. */
	SDL_LogPriority gpu_log_priority = SDL_GetLogPriority(SDL_LOG_CATEGORY_GPU);
	SDL_SetLogPriority(SDL_LOG_CATEGORY_GPU, SDL_LOG_PRIORITY_VERBOSE);
	fprintf(stderr, "    gpu: creating Android device with %s Vulkan driver%s%s (Android API %d, SDL %d) v156\n",
	        loader ? "custom" : "system",
	        loader && getenv("NATIV_CUSTOM_DRIVER_LABEL") ? " " : "",
	        loader && getenv("NATIV_CUSTOM_DRIVER_LABEL") ? getenv("NATIV_CUSTOM_DRIVER_LABEL") : "",
	        SDL_GetAndroidSDKVersion(), SDL_GetVersion());
#endif
	SDL_GPUDevice *d = create_gpu_device();
#ifdef __ANDROID__
	if (!d && loader) {
		fprintf(stderr, "    gpu: custom Vulkan device unavailable (%s), trying the system driver in this process\n", SDL_GetError());
		SDL_SetHintWithPriority(SDL_HINT_VULKAN_LIBRARY, "libvulkan.so", SDL_HINT_OVERRIDE);
		d = create_gpu_device();
		if (!d) {
			/* v112: custom driver (PanVK Mali-G57, log v110) stays
			 * mapped here, so the in-process "system" retry still
			 * ran through it and failed identically, leaving a
			 * black software path. Leave a marker for the launcher
			 * (clears selection, tells player ID/EN) and exit this
			 * :game process: next Play is fresh-process stock. */
			const char *data = getenv("NATIV_DATA");
			char path[1200];
			snprintf(path, sizeof path, "%s/driver-fallback.txt", data && *data ? data : ".");
			FILE *mf = fopen(path, "w");
			if (mf) { fprintf(mf, "loader=%s\ndriver=%s\ngpu=%s\nerror=%s\n", loader,
				        getenv("NATIV_CUSTOM_DRIVER_LABEL") ? getenv("NATIV_CUSTOM_DRIVER_LABEL") : "",
				        vk_device_name, SDL_GetError()); fclose(mf); }
			fprintf(stderr, "    gpu: custom driver failed and in-process system retry failed too (%s); exiting for fresh-process stock fallback, marker %s\n",
			        SDL_GetError(), path);
			fflush(stderr);
			_exit(42);
		}
	}
	SDL_SetLogPriority(SDL_LOG_CATEGORY_GPU, gpu_log_priority);
#endif
#ifdef RECOMP_MTL_ARCHIVE
	if (d && (SDL_GetGPUShaderFormats(d) & SDL_GPU_SHADERFORMAT_METALLIB) && msl_cache_dir() && !msl_salt()) mtl_archive_on = mtl_archive_open(msl_cache_dir(), msl_lib_store);
#endif
	if (d) fprintf(stderr, "    gpu: %s device %s%s\n", SDL_GetGPUDeviceDriver(d), SDL_GetStringProperty(SDL_GetGPUDeviceProperties(d), SDL_PROP_GPU_DEVICE_NAME_STRING, "?"), vk_fragment_stores ? " (robustBufferAccess, fragmentStoresAndAtomics on)" : "");
	if (d) {
		const char *name = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(d), SDL_PROP_GPU_DEVICE_NAME_STRING, "");
		metrics_set_gpu_name(name);
#ifdef __ANDROID__
		/* Samsung's Xclipse 940 compiler can fault when linking shaders with UnpackHalf2x16. */
		int exact_half = !strcmp(name, "Samsung Xclipse 940");
		usse_spirv_set_f16_exact_default(exact_half);
		const char *override = getenv("RECOMP_GPU_F16");
		if (exact_half && (!override || !*override))
			fprintf(stderr, "    gpu: exact F16 conversion enabled for Samsung Xclipse 940\n");
#endif
	}
	return d;
}
/* D24_UNORM_S8_UINT isn't supported on Metal/Apple Silicon (no 24-bit depth format at all there);
 * query what the device actually supports instead of hardcoding one -- D32_FLOAT_S8_UINT is the
 * common combined depth-stencil fallback. */
static SDL_GPUTextureFormat depth_format(void) {
	static SDL_GPUTextureFormat f; static int have;
	if (!have) {
		have = 1;
		f = SDL_GPUTextureSupportsFormat(gpu(), SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)
		    ? SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT : SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
	}
	return f;
}
static uint32_t index_at(const GfxDraw *d, uint32_t i) { return d->index_format ? RD32(d->indices + 4 * i) : RD16(d->indices + 2 * i); }

/* ---------------------------------------------------------------- shader modules, per translated program */
typedef struct { uint32_t addr, hash, hash2; int kind; uint32_t cube_mask, snap_mask; int pa_words; SDL_GPUShader *shader;   /* hash: the program's content; hash2: the vertex program's for a fragment shader (its varyings) */ int ok, pending; int smp_units[16]; int nsmp; int fetch; int ldst_sa[8], nldst, frag_ldst_storage; uint32_t ldst_extent[8];   /* Senran v9: declared uniform-buffer bytes from each LDST pointer (usse_ldst_window_bytes), 0 = full window */
	uint32_t layout_hash; int pcf_unit, pcf, points, fzero, motion; int hnext; int low, prebuilt; uint64_t spv_hash, rid; int warm, wrefs, pred; uint64_t wkey; uint64_t lib_key; int on_disk; uint64_t used; } ShaderEntry;   /* used: Senran v36 LRU clock (shader_clock) for bounded eviction */   /* lib_key: its MSL cache file's, while that has no library yet (its first pipeline keeps one: mtl_archive.m); on_disk: that file is kept (not a predicted shader's) */   /* warm: a warm-up build's (outside the table: built, then released once wrefs reaches 0), wkey its key in warm.txt; low: queued behind every build a draw waits for (a shader recipe's prebuild; cleared when a draw wants it: bq_promote); prebuilt: made from a recipe, no draw has used it yet; spv_hash: its module's words (RECOMP_SHADER_RECIPES_VERIFY); rid: its recipe's id (0 none) */   /* pending: a build worker is compiling shader (gpu_async); shader and ok are final once it reads 0 */   /* fzero: a FRAGCOLOR program's blend-unit variant, its usse_fragment_fb_blend class (usse_spirv_set_fetch_zero; fetch 3 or 4), 0 none */   /* points: the point-sprite variant (usse_spirv_set_points) */   /* pcf: the filtered-shadow taps the module was built with (shadow_filter), on pcf_unit */   /* layout_hash: a vertex program's fetch plan (vf_plan: the draw's attribute layout the module decodes itself), 0 for the PA-record variant and for fragment programs */   /* ldst_sa: SA words holding the guest pointers the program's LDSTs read through (SpirvModule.ldst_sa) */   /* fetch: SpirvModule.frag_fetch -- 1 samples the framebuffer copy at binding nsmp, 2 reads it as a framebuffer-fetch input */   /* kind: the colour target's, for fragment programs (-1 vertex); cube_mask: which units are cube maps (baked into the module) */
/* the shader table: never evicted (pipelines point at their shaders); looked up through a hash of the program's content
 * hash and its vertex program's -- a linear search over a long session's ~1500 variants ran for every draw. 2048 entries
 * filled in a 10-minute Killzone session with render-scale changes (each scale adds snap variants) */
#define MAXSHADER 8192
#define SHADER_HASH 4096
static ShaderEntry shaders[MAXSHADER]; static int nshaders; static int shader_head[SHADER_HASH];   /* bucket heads: index + 1 */
static uint64_t shader_clock; static uint32_t n_shader_evictions;   /* Senran v36 */
/* Senran v36: the table was never evicted, so a long session with many render-scale
 * changes accumulated every snap variant's SDL shader (driver memory) until bad_alloc.
 * Soft cap (default 4096, RECOMP_GPU_SHADER_CAP, clamped 256..MAXSHADER): at the cap
 * shader_new reuses the least-recently-used slot that no pipeline/query/recipe still
 * references and that is not being built (shader_evict_slot, below the pipeline table).
 * A just-found/just-made entry is newest, so a caller holding vs while fs is created
 * cannot lose it. If nothing is evictable the table still grows to MAXSHADER, then the
 * old software-path fallback applies. */
static int shader_cap(void) { static int cap = -1; if (cap < 0) { const char *e = getenv("RECOMP_GPU_SHADER_CAP"); cap = e && atoi(e) > 0 ? atoi(e) : 4096; if (cap < 256) cap = 256; if (cap > MAXSHADER) cap = MAXSHADER; } return cap; }
static ShaderEntry *shader_evict_slot(void);   /* below query_pipeline: needs pipelines + qpipes + recipes */

/* TEMP diagnostic (RECOMP_GPU_DEBUG_FLAT): a hand-written, known-good MSL pair bypassing the
 * translator entirely -- an oversized full-screen triangle (ignores the vertex buffer) and a flat
 * red fragment shader (ignores everything). If this renders, the pipeline/render-pass mechanics
 * are fine and the bug is in a translated shader's own math; if it doesn't, it's pipeline/pass
 * state. Declares none of the real resources (no storage buffer/samplers/uniforms). */
static const char *flat_msl =
	"#include <metal_stdlib>\nusing namespace metal;\n"
	"struct VOut { float4 position [[position]]; };\n"
	"vertex VOut main0(uint vid [[vertex_id]]) {\n"
	"  float2 p[3] = { float2(-1,1), float2(3,1), float2(-1,-3) };\n"
	"  VOut o; o.position = float4(p[vid], 0, 1); return o;\n"
	"}\n"
	"fragment float4 main0_frag(VOut in [[stage_in]]) { return float4(1,0,0,1); }\n"
	/* visualizes the real vertex shader's own location-0 varying directly, to tell an upstream
	 * (vertex-side) colour bug from a downstream (fragment-side) one */
	"struct VIn { float4 v0 [[user(locn0)]]; };\n"
	"fragment float4 main0_vis(VIn in [[stage_in]]) { return in.v0; }\n";

typedef struct { uint64_t msl_us, compile_us; int cached, no_disk; uint64_t lib_key; int on_disk, from_lib; } ShaderBuildTimes;   /* one make_shader call's (the t_shader_* totals are shared with the build workers); no_disk (in): the MSL isn't kept in the shader cache's files (a predicted shader's: the OS's cache is the point, and Killzone's ~10000 would be gigabytes) */
static SDL_GPUShader *make_shader(SpirvModule *m, int is_fragment, int nsmp, int nsbuf, uint32_t addr, ShaderBuildTimes *bt) {   /* nsbuf: vertex storage buffers (the PA input, plus the LDST windows); any thread (gpu_async) */
	SDL_GPUShaderFormat fmt = SDL_GetGPUShaderFormats(gpu());
	const void *code; size_t code_size; const char *entry = "main";
	const char *flatmode = getenv("RECOMP_GPU_DEBUG_FLAT");
	int flat = flatmode && (!strcmp(flatmode, "1") || !strcmp(flatmode, "both") || (is_fragment ? (!strcmp(flatmode, "frag") || !strcmp(flatmode, "vis")) : !strcmp(flatmode, "vert")));
	if (flat && (fmt & SDL_GPU_SHADERFORMAT_MSL)) {
		SDL_GPUShaderCreateInfo ci = {0};
		ci.code = (const Uint8 *)flat_msl; ci.code_size = strlen(flat_msl) + 1; ci.format = SDL_GPU_SHADERFORMAT_MSL;
		ci.entrypoint = !is_fragment ? "main0" : (flatmode && !strcmp(flatmode, "vis")) ? "main0_vis" : "main0_frag";
		ci.stage = is_fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
		SDL_GPUShader *sh = SDL_CreateGPUShader(gpu(), &ci);
		if (!sh) fprintf(stderr, "    gpu: flat shader failed: %s\n", SDL_GetError());
		return sh;
	}
#ifdef RECOMP_SPIRV_CROSS
	size_t mlen = 0; void *msl = 0; MslLib lib = {0}; uint64_t key = 0;
	if (fmt & SDL_GPU_SHADERFORMAT_MSL) {
		uint64_t tx0 = us_now();
		key = msl_cache_key(m->words, m->nwords, is_fragment, nsmp, nsbuf);
#ifdef RECOMP_MTL_ARCHIVE
		MslLib *want_lib = mtl_archive_on ? &lib : 0;
#else
		MslLib *want_lib = 0;
#endif
		msl = msl_cache_get(key, m->words, m->nwords, is_fragment, nsmp, nsbuf, &mlen, want_lib);   /* the cache (above), else spirv-cross, and the cache remembers */
		if (msl) { bt->cached = 1; bt->on_disk = 1; __atomic_add_fetch(&n_shader_cached, 1, __ATOMIC_RELAXED); }
		else { msl = spirv_cross_to_msl(m->words, m->nwords, is_fragment, nsmp, nsbuf, m->uniform_slim ? (m->motion ? 4 : 2) : (m->motion ? 2 : 1), &mlen); if (msl && !bt->no_disk) bt->on_disk = msl_cache_put(key, m->words, m->nwords, is_fragment, nsmp, nsbuf, msl, mlen); }
		bt->msl_us = us_now() - tx0; __atomic_add_fetch(&t_shader_msl, bt->msl_us, __ATOMIC_RELAXED);
		if (!msl) return 0;
		/* RECOMP_GPU_DEBUG_DUMP=1: save each shader's cross-compiled MSL to /tmp/gpudump_<addr>_<stage>.metal
		 * (keyed by guest address, not a bare counter -- that's what made the earlier version of
		 * this useful for bisecting a real bug down to one specific program's generated source) */
		if (getenv("RECOMP_GPU_DEBUG_DUMP")) { char path[64]; snprintf(path, sizeof path, "/tmp/gpudump_%08x_%s.metal", addr, is_fragment ? "frag" : "vert");
			FILE *f = fopen(path, "wb"); if (f) { fwrite(msl, 1, mlen, f); fclose(f); } }
		{ const char *salt_tag = msl_salt(); const int salt = salt_tag != 0;   /* RECOMP_GPU_SALT_MSL=1 (measurement): a unique comment per shader, so the OS's Metal compiler cache never hits -- a first-ever compile; =<tag>: the same comment on every shader, a machine whose cache has seen none of them until a run with that tag (the warm-up's test) */
		  if (salt) { static unsigned n; char tag[96]; int tl = strcmp(salt_tag, "1") ? snprintf(tag, sizeof tag, "\n// salt %.60s\n", salt_tag) : snprintf(tag, sizeof tag, "\n// salt %d %u\n", (int)getpid(), __atomic_fetch_add(&n, 1, __ATOMIC_RELAXED)); char *m2 = realloc(msl, mlen + (size_t)tl); if (m2) { memcpy(m2 + mlen - 1, tag, (size_t)tl + 1); msl = m2; mlen += (size_t)tl; } } }
		code = msl; code_size = mlen; entry = "main0"; fmt = SDL_GPU_SHADERFORMAT_MSL;   /* spirv-cross's MSL entry point name; `fmt` must name exactly the one format being provided, not every format the device supports */
#ifdef RECOMP_MTL_ARCHIVE
		if (lib.air && !msl_salt()) { code = lib.air; code_size = lib.n; entry = lib.entry; fmt = SDL_GPU_SHADERFORMAT_METALLIB; bt->from_lib = 1; }   /* this machine compiled it before: its library, not the MSL (Metal's compile of it: ~70 ms cold) */
		else if (mtl_archive_on && bt->on_disk && !msl_salt()) bt->lib_key = key;   /* (its first pipeline keeps its library) */
#endif
	} else
#endif
	{ code = m->words; code_size = 4 * (size_t)m->nwords; fmt = SDL_GPU_SHADERFORMAT_SPIRV; }
	SDL_GPUShaderCreateInfo ci = {0};
	ci.code = code; ci.code_size = code_size; ci.entrypoint = entry; ci.format = fmt;
	ci.stage = is_fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
	ci.num_samplers = !flat ? (uint32_t)nsmp : 0;   /* (a vertex program's own textures too: usse_spirv.c's vertex SMP) */
	ci.num_storage_buffers = !flat ? (uint32_t)nsbuf : 0;
	ci.num_uniform_buffers = flat ? 0 : m->uniform_slim ? (m->motion ? 4 : 2) : (m->motion ? 2 : 1); /* v106 SA+tail (+prev SA+tail) */
	uint64_t tc0 = us_now();
	SDL_GPUShader *sh = SDL_CreateGPUShader(gpu(), &ci);
#ifdef RECOMP_MTL_ARCHIVE
	if (bt->from_lib && sh) __atomic_add_fetch(&n_shader_libs, 1, __ATOMIC_RELAXED);
	if (bt->from_lib && !sh) {   /* a kept library Metal won't take (another OS's compiler's?): the MSL, and its library kept again */
		static int said; if (!said++) fprintf(stderr, "    gpu: shader archive: a kept library didn't load (%s): compiling the MSL\n", SDL_GetError());
		ci.code = msl; ci.code_size = mlen; ci.entrypoint = entry = "main0"; ci.format = fmt = SDL_GPU_SHADERFORMAT_MSL; bt->from_lib = 0; bt->lib_key = key;
		sh = SDL_CreateGPUShader(gpu(), &ci);
	}
#endif
	bt->compile_us = us_now() - tc0; __atomic_add_fetch(&t_shader_compile, bt->compile_us, __ATOMIC_RELAXED);
	if (!sh) fprintf(stderr, "    gpu: make_shader: fmt=%u stage=%d samplers=%u storage=%u uniforms=%u code_size=%zu entry=%s err=%s\n",
	                  (unsigned)fmt, ci.stage, ci.num_samplers, ci.num_storage_buffers, ci.num_uniform_buffers, code_size, entry, SDL_GetError());
#ifdef RECOMP_SPIRV_CROSS
	free(msl); free(lib.air);
#endif
	return sh;
}
/* FRAGCOLOR_USED on the GPU (the Vita's programmable blending: the fragment program starts from its pixel's
 * colour, see gfx_gpu_draw): how the translated program gets that colour. 1 = copy: the colour target is
 * copied before the draw (a copy pass between two render passes) and the copy sampled at gl_FragCoord --
 * works on every backend. 2 = fb: framebuffer fetch -- the program reads [[color(0)]] from tile memory, no
 * copy, no pass split, and in primitive order (a draw's later triangles see its earlier ones, as on the
 * hardware and in gfx_soft.c; the copy path read the pre-draw colour for the whole draw). Metal on Apple GPUs
 * only (spirv-cross emits it, Metal supports it on Apple silicon). The default is fb there, copy elsewhere;
 * RECOMP_GPU_FETCH=copy|fb overrides. Decided once, before the first shader is translated (the mode is
 * baked into the fragment module). */
static int fetch_mode(void) {
	static int m;
	if (!m) {
		int msl = (SDL_GetGPUShaderFormats(gpu()) & SDL_GPU_SHADERFORMAT_MSL) != 0;
#if defined(__APPLE__) && defined(__aarch64__)
		m = msl ? 2 : 1;
#else
		m = 1;
#endif
		const char *e = getenv("RECOMP_GPU_FETCH");
		if (e && !strcmp(e, "copy")) m = 1;
		else if (e && !strcmp(e, "fb")) { if (msl) m = 2; else fprintf(stderr, "    gpu: RECOMP_GPU_FETCH=fb needs the Metal backend: FRAGCOLOR draws copy the target\n"); }
		else if (e && *e) fprintf(stderr, "    gpu: RECOMP_GPU_FETCH=%s: not copy or fb, ignored\n", e);
		usse_spirv_set_fetch_mode(m);
		{	/* the lean F16 conversion: verified bit-exact on Apple silicon's GPU only (usse_spirv.c); RECOMP_GPU_F16_LEAN=0 for the old form */
			const char *l = getenv("RECOMP_GPU_F16_LEAN");
#if defined(__APPLE__) && defined(__aarch64__)
			usse_spirv_set_f16_lean(msl && !(l && *l == '0'));
#else
			usse_spirv_set_f16_lean(l && *l == '1');
#endif
		}
		if (trace_sync()) fprintf(stderr, "gpu trace: FRAGCOLOR fetch mode %s\n", m == 2 ? "fb (framebuffer fetch)" : "copy");
	}
	return m;
}
/* canonical varyings (usse_spirv_set_canonical_varyings): a fragment shader no longer depends on the vertex program it is
 * drawn with -- its key drops the pairing (ShaderEntry.hash2 0), the draw pushes the vertex program's component counts
 * (UsseDrawUniforms.vfetch[2..3]), and a fragment program's shader can be built from its own bytes alone (a recipe needs no
 * vertex program registered). RECOMP_GPU_CANON_VARY=0: the positional layout, a fragment shader per pairing, as before */
static int canon_vary_on(void) {
	static int on = -1;
	if (on < 0) { const char *e = getenv("RECOMP_GPU_CANON_VARY"); on = !(e && *e == '0'); usse_spirv_set_canonical_varyings(on); }
	return on;
}
/* predicted shaders (RECOMP_SHADER_PREDICT=0: off): with canonical varyings a fragment shader's variant follows from its
 * program's bytes -- the kind only for a raw-word colour, cube units from its 3-component reads (usse_spirv_predict_cube),
 * its samplers from its own literals and dependent-sampler table, no render-scale snap: 2071 of Killzone's 2077 recorded
 * fragment shaders were exactly that (the 6 others 2x snap variants). So once the recipes' warm-up is done it builds every
 * other fragment program in the game's files in that variant and releases it (warm.txt keeps what was built: once per
 * machine): a level nobody recorded finds its shader libraries in the OS's cache. Pipelines aren't predicted: their state
 * is the draw's. Vertex programs neither: their fetch plans are the game's vertex formats */
/* predicted pipelines (RECOMP_PIPE_PREDICT=0|1; on by default on Vulkan with an NVIDIA device): on Vulkan a shader module
 * compiles nothing, the pipeline is the whole cost -- but NVIDIA's driver keeps a compiled fragment stage for any other
 * vertex shader and target format with the same blend and depth/stencil state (scratchpad pipereuse: 120 Killzone
 * pipelines 12.6 s cold, 0.86 s again with another vertex shader, 10.4 s with another blend; Mesa's RADV recompiles for
 * a new vertex shader instead). So each predicted fragment shader is also built into pipelines with a stand-in vertex
 * shader (any vertex shader fits any fragment shader with canonical varyings) in the recipes' most common states
 * (pred_states) -- Killzone: 5 (blend, depth/stencil) states hold 90% of its recorded pipelines */
/* one pipeline layout for every vertex shader (RECOMP_GPU_VS_LAYOUT=0|1; on by default on Vulkan): each declares two
 * storage buffers, the PA input and the LDST windows, whether it has windows or not (a window-less draw binds the PA
 * buffer twice). A Vulkan pipeline's layout is the whole pipeline's: NVIDIA recompiled a fragment stage it had for every
 * vertex shader whose layout differed -- a skinned one's second buffer recompiled all 120 a stand-in had built (12.6 s),
 * with one layout for all it took 1.3 s (scratchpad pipereuse). Off on Metal: its argument tables are per stage, and the
 * MSL would change for nothing */
static int vs_layout_uniform(void) {
	static int on = -1;
	if (on < 0) { const char *e = getenv("RECOMP_GPU_VS_LAYOUT"); on = e && *e ? *e != '0' : !(SDL_GetGPUShaderFormats(gpu()) & SDL_GPU_SHADERFORMAT_MSL); }
	return on;
}
static int pipe_predict_on(void) {
	static int on = -1;
	if (on < 0) {
		const char *e = getenv("RECOMP_PIPE_PREDICT");
		if (e && *e) on = *e != '0';
		else { const char *name = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(gpu()), SDL_PROP_GPU_DEVICE_NAME_STRING, "");
			/* vc217: Android Vulkan (Mali/Adreno) too, following shader_prep -- the warm-up alone only
			 * covers this phone's recorded recipes, so unrecorded variants compiled at first draw */
			extern int settings_int(const char *, int);
			const int msl = (SDL_GetGPUShaderFormats(gpu()) & SDL_GPU_SHADERFORMAT_MSL) != 0;
#ifdef __ANDROID__
			const int android_vulkan = !msl;
#else
			const int android_vulkan = 0;
#endif
			on = shader_predict_default(canon_vary_on(), msl, name && strstr(name, "NVIDIA") != 0,
			                            android_vulkan, settings_int("shader_prep", 1));
			if (on && android_vulkan) fprintf(stderr, "    gpu: shader predict vc217: on (Android Vulkan, shader_prep on; RECOMP_PIPE_PREDICT=0 off)\n"); }
	}
	return on;
}
static int predict_on(void) {   /* (Metal by default, where the shader library is most of the cost; on Vulkan only for predicted pipelines -- a module alone compiles nothing; RECOMP_SHADER_PREDICT=1 forces it) */
	static int on = -1;
	if (on < 0) { const char *e = getenv("RECOMP_SHADER_PREDICT"); on = canon_vary_on() && (e && *e ? *e != '0' : (SDL_GetGPUShaderFormats(gpu()) & SDL_GPU_SHADERFORMAT_MSL) != 0 || pipe_predict_on()); }
	return on;
}
/* filtered shadows (settings "shadow_filter": 0 the game's own single sample, 1 soft -- the default -- 2 softer;
 * RECOMP_SHADOW_FILTER wins): a fragment program that names one of its samplers like a shadow map (Uncharted's
 * resolve: g_tShadowMap) is built with usse_spirv_set_pcf -- 16 taps on a 4x4 grid, one (soft) or two (softer)
 * shadow-map texels apart at 1x, whatever the render scale -- and averages its own compare over them. The Vita
 * takes one tap: at a PC resolution every sunlit leaf showed hard, texel-sized steps. */
static int g_points_draw;   /* gfx_gpu_draw: this draw is SCE_GXM_PRIMITIVE_POINTS sprites (get_shader picks the point-sprite variants) */
static int g_motion_draw;   /* gfx_gpu_draw: get_shader wants a vertex program's motion variant (usse_spirv_set_motion; the motion pass, RECOMP_MV) */
static int g_fzero_draw;    /* gfx_gpu_draw: this draw's fragment program's framebuffer blend goes to the blend unit -- its usse_fragment_fb_blend class (get_shader picks that variant) */
static int shadow_filter_want(void) {
	extern int settings_int(const char *, int); extern unsigned settings_gen(void);
	if (cpu_lean2()) { static int cached = -1; static unsigned gen; static const char *env_seen;
		unsigned g = settings_gen();
		if (cached >= 0 && g == gen) return cached;
		if (!env_seen) env_seen = getenv("RECOMP_SHADOW_FILTER");
		int n = env_seen ? atoi(env_seen) : settings_int("shadow_filter", 1);
		cached = n < 0 ? 0 : n > 2 ? 2 : n; gen = g; return cached; }
	const char *e = getenv("RECOMP_SHADOW_FILTER"); int n = e ? atoi(e) : settings_int("shadow_filter", 1);
	return n < 0 ? 0 : n > 2 ? 2 : n;
}
/* the texture unit a fragment program samples its shadow map through: a sampler parameter (category 2) whose
 * name says "shadow", -1 for none. By content hash: the shader patcher reuses addresses for other programs. */
static int shadow_unit(uint32_t prog, uint32_t hash) {
	static struct { uint32_t hash; int unit; } memo[1024]; static int nmemo;
	if (cpu_lean2()) { uint32_t slot = (hash * 2654435761u) >> 22;
		for (int i = 0; i < 1024; i++) { uint32_t j = (slot + i) & 1023;
			if (!memo[j].hash) break;
			if (memo[j].hash == hash) return memo[j].unit; } }
	else for (int i = 0; i < nmemo; i++) if (memo[i].hash == hash) return memo[i].unit;
	int unit = -1;
	uint32_t cnt = RD32(prog + 0x24), base = prog + 0x28 + RD32(prog + 0x28);
	for (uint32_t i = 0; i < cnt && i < 64 && unit < 0; i++) {
		uint32_t p = base + 16 * i;
		if ((RD16(p + 4) & 15) != 2) continue;
		const char *name = (const char *)G(p + (int32_t)RD32(p));
		char low[64]; size_t k = 0; for (; k < sizeof low - 1 && name[k]; k++) low[k] = (char)tolower((unsigned char)name[k]); low[k] = 0;
		if (strstr(low, "shadow")) { int r = (int32_t)RD32(p + 12); if (r >= 0 && r < 16) unit = r; }
	}
	if (cpu_lean2() && hash) { uint32_t slot = (hash * 2654435761u) >> 22;
		for (int i = 0; i < 1024; i++) { uint32_t j = (slot + i) & 1023;
			if (!memo[j].hash || memo[j].hash == hash) { memo[j].hash = hash; memo[j].unit = unit; break; } } }
	else if (nmemo < 512) { memo[nmemo].hash = hash; memo[nmemo].unit = unit; nmemo++; }
	return unit;
}
/* ---------------------------------------------------------------- asynchronous builds
 * A first-ever Metal compile of a translated program takes 10-180 ms: Killzone's frame_3408 replayed with the
 * OS compiler cache defeated (RECOMP_GPU_SALT_MSL) built 320 shaders in 21.4 s, 67 ms each. They ran on the
 * render thread at each program's first draw, so every new effect, enemy or room froze the game for a few
 * frames -- and a translator change (usse_spirv.c) makes every shader first-ever again. gpu_async (on with a
 * window, i.e. in play): the MSL step and the compile run on build workers, and so does a pipeline once both
 * its shaders exist (Vulkan's driver compiles there); a draw whose shader or pipeline is still being built is
 * skipped -- the object shows up a few frames late instead of the game stopping -- as emulators' asynchronous
 * shader modes do. Translation (0.06 ms a program) stays on the render thread: the translator's set_* switches
 * are global. Headless runs and replays build synchronously, so the gate's and the shots' output stays
 * deterministic; RECOMP_GPU_ASYNC=0|1 overrides, RECOMP_GPU_ASYNC_THREADS=n sets the workers (default two thirds
 * of the cores, 1-8; below the game's threads in priority). Creation is safe off the render thread: SDL's Metal backend calls only MTLDevice
 * methods there and its Vulkan backend locks its layout caches (SDL 3.4's SDL_gpu_metal.m / SDL_gpu_vulkan.c);
 * no command buffer is touched. */
static int gpu_async(void) {
	static int v = -1;
	if (v < 0) { extern int window_active(void); const char *e = getenv("RECOMP_GPU_ASYNC"); v = e && *e ? atoi(e) != 0 : window_active(); }
	return v;
}
/* gpu_overlap (with gpu_async; RECOMP_GPU_OVERLAP=0 off): a draw that must wait for its builds (not skippable: see
 * skip_lossless) no longer waits at the draw -- it goes into the batch with its pipeline still pending, and the batch's
 * flush waits for them all at once. A pipeline whose shaders are still compiling waits in bq_wait and is queued as they
 * finish (bq_release), so the next draws' shaders compile alongside instead of after. It was one build at a time while the
 * other workers idled: Killzone's first visit through a door waited for ~20 shaders and ~10 pipelines in turn (2026-10-20). */
static int gpu_overlap(void) {
	static int v = -1;
	if (v < 0) { const char *e = getenv("RECOMP_GPU_OVERLAP"); v = gpu_async() && !(e && *e == '0'); }
	return v;
}
typedef struct { ShaderEntry *e; SpirvModule m; int is_frag, nsmp, nsbuf; uint32_t addr; uint64_t t0, xlate_us; int async; } ShaderJob;   /* nsmp/nsbuf: make_shader's */
typedef struct { struct PipeEntry *p; SDL_GPUGraphicsPipelineCreateInfo ci; SDL_GPUColorTargetDescription ctd; uint32_t vprog, fprog; uint64_t t0; int async;
	ShaderEntry *vse, *fse; int null_fs; int warm; uint64_t wkey; } PipeJob;   /* warm: a warm-up build's (p outside the table: the pipeline is released when built) */   /* vse/fse: its shaders -- their objects go into ci when it's built (gpu_overlap: queued while they were still building) */   /* ci's colour target is ctd (pipeline_build points it there) */
typedef struct { struct ViewVariant *slot; char *src; const char *entry; SDL_GPUShader *vsh; int fmt; uint64_t t0; } ViewJob;   /* a baked view variant (view_pipeline_for): its MSL text, owned by the job */
typedef struct BuildJob { struct BuildJob *next; int is_pipe; ShaderJob sj; PipeJob pj; ViewJob vj; int low, prebuild; } BuildJob;   /* is_pipe: 0 a shader, 1 a pipeline, 2 a view variant; low: 1 in bq_head[2] (what registered programs complete), 2 in bq_head[3] (the warm-up and predicted passes) -- bq_promote clears it; prebuild: a shader recipe's (counted in bq_low until done) */
static uint32_t n_async_skips;   /* draws skipped this frame: a build in flight */
/* the shader recipes' warm-up builds (below, with the recipes): done ones reported to the render thread, which releases them */
static pthread_mutex_t warm_m = PTHREAD_MUTEX_INITIALIZER;
static struct WarmDone { uint64_t key; int kind; } *warm_dones; static int nwarm_dones, warm_dones_cap;
static struct WarmRel { ShaderEntry *e; SDL_GPUGraphicsPipeline *pipe; } *warm_rels; static int nwarm_rels, warm_rels_cap;
static int warm_record;   /* warm.txt is open: every build that works goes into it (the OS's shader cache has it from then on) */
static uint32_t prep_built;   /* the warm-up's builds finished, shaders and pipelines (any thread: the shader prep card's progress, below) */
enum { PREP_OFF, PREP_MEASURE, PREP_QUIET, PREP_CARD, PREP_BACKGROUND, PREP_FINISHED };
static int prep_state;   /* (under the renderer lock; read by the overlay without it) */
static int prep_first_all;   /* vc217: first play, card through recipes + every predicted shader/pipeline */
static void prep_account(int n) { if (prep_first_all && n > 0) __atomic_add_fetch(&prep_built, (uint32_t)n, __ATOMIC_RELAXED); }   /* scanned/already-warm work counts toward the card */
static void warm_done(uint64_t key, int kind, int ok) {   /* any thread: a build that worked, for warm.txt */
	if (!ok || !key || !__atomic_load_n(&warm_record, __ATOMIC_RELAXED)) return;
	pthread_mutex_lock(&warm_m);
	if (nwarm_dones == warm_dones_cap) { int c = warm_dones_cap ? 2 * warm_dones_cap : 1024; struct WarmDone *n = realloc(warm_dones, c * sizeof *n); if (n) { warm_dones = n; warm_dones_cap = c; } }
	if (nwarm_dones < warm_dones_cap) warm_dones[nwarm_dones++] = (struct WarmDone){ key, kind };
	pthread_mutex_unlock(&warm_m);
}
static void warm_release(ShaderEntry *e, SDL_GPUGraphicsPipeline *pipe) {   /* any thread: for the render thread to release */
	pthread_mutex_lock(&warm_m);
	if (nwarm_rels == warm_rels_cap) { int c = warm_rels_cap ? 2 * warm_rels_cap : 1024; struct WarmRel *n = realloc(warm_rels, c * sizeof *n); if (n) { warm_rels = n; warm_rels_cap = c; } }
	if (nwarm_rels < warm_rels_cap) warm_rels[nwarm_rels++] = (struct WarmRel){ e, pipe };
	pthread_mutex_unlock(&warm_m);
}
static void warm_unref(ShaderEntry *e) { if (e && !__atomic_sub_fetch(&e->wrefs, 1, __ATOMIC_ACQ_REL)) warm_release(e, 0); }
static void bq_release(void);   /* (the build queue, below) */
static void shader_build(ShaderJob *j) {   /* the MSL and the compile, on the render thread or a build worker; then the entry is final */
	ShaderEntry *e = j->e; ShaderBuildTimes bt = {0}; bt.no_disk = e->pred;
	SDL_GPUShader *sh = make_shader(&j->m, j->is_frag, j->nsmp, j->nsbuf, j->addr, &bt);
	usse_spirv_free(&j->m);
	if (hitch_log() && !e->prebuilt) fprintf(stderr, "    gpu hitch: %s shader %#x kind %d snap %#x layout %08x %s in %.2f ms (translate %.2f, msl %.2f%s, compile %.2f)\n", j->is_frag ? "fragment" : "vertex", j->addr, e->kind, e->snap_mask, e->layout_hash,
	                         j->async ? "ready (built by a worker)" : "built", (us_now() - j->t0) / 1e3, j->xlate_us / 1e3, bt.msl_us / 1e3, bt.cached ? " cached" : "", bt.compile_us / 1e3);
	if (!sh) fprintf(stderr, "    gpu: %#x: SDL_CreateGPUShader failed: %s\n", j->addr, SDL_GetError());
	e->shader = sh; e->ok = sh != 0; e->lib_key = bt.lib_key; e->on_disk = bt.on_disk;
	__atomic_store_n(&e->pending, 0, __ATOMIC_RELEASE);
	bq_release();
	warm_done(e->wkey, 's', e->ok);
	if (e->warm) { __atomic_add_fetch(&prep_built, 1, __ATOMIC_RELAXED); warm_unref(e); }
}
static void pipeline_build(PipeJob *j);   /* (with the pipelines, below) */
static void view_variant_build(ViewJob *j);   /* (with the views, below) */
static pthread_mutex_t bq_m = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t bq_c = PTHREAD_COND_INITIALIZER, bq_idle = PTHREAD_COND_INITIALIZER;
static int bq_inflight;   /* queued or building (or waiting for their shaders: bq_wait) */
static BuildJob *bq_wait;   /* pipeline jobs whose shaders are still building (gpu_overlap): queued by bq_release as each shader is done */
static BuildJob *bq_head[4], *bq_tail[4];   /* [0] pipelines (their shaders are done: nearest to drawing), [1] shaders, [2] the prebuilds of programs the game registered (a level's, on its load screen),
                                              * [3] the bulk prebuilds (the warm-up of every recipe, the predicted pass): low, [3] only when [2] is empty */
static int bq_low;   /* the recipes' jobs not done yet (BuildJob.prebuild): not the game waiting (gfx_gpu_build_status) */
static int bq_low_active, bq_low_cap;   /* workers on bq_head[2] and [3] jobs now, and at most: RECOMP_SHADER_PREBUILD_RESERVE (default 2) stay free for what a draw
                                         * wants -- with all 8 on prebuilds, a draw's promoted build waited for one of them to finish a cold compile of up to ~2 s */
static int bq_stopping, bq_running;   /* gfx_gpu_builds_stop: no job starts any more; jobs a worker is running now */
static int bq_bulk_active, bq_bulk_cap = 1 << 30;   /* workers on bq_head[3] jobs now, and at most (pred_throttle lowers it: not a level's own prebuilds) */
static int bq_workers;   /* 0 not started, -1 none could start */
/* Senran v8/v10: pin shader/pipeline build workers to the little cores (lowest
 * cpu_capacity) so a burst of compiles cannot evict the game/render threads from
 * the big cores of a big.LITTLE phone (thread_place.c; RECOMP_WORKER_AFFINITY=0
 * or RECOMP_THREAD_PLACE=0 leaves affinity alone; nice 10 below still applies). */
static void worker_affinity_little(void) { thread_place_little("build workers"); }
static void *build_worker(void *arg) {
	(void)arg;
	worker_affinity_little();
#ifdef __APPLE__
	pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);   /* below the game's threads; the Metal compiler service runs at the requester's QoS. Frame_3408 cold: as fast as the default class (8 workers 4.0 s, 6 workers 4.7 vs 4.9) */
#elif defined(__linux__)
	setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);   /* (the Vulkan driver compiles on this thread) */
#endif
	for (;;) {
		pthread_mutex_lock(&bq_m);
		#define BQ_LOW_OK (bq_low_active < bq_low_cap)
		while (bq_stopping || (!bq_head[0] && !bq_head[1] && !(bq_head[2] && BQ_LOW_OK) && !(bq_head[3] && BQ_LOW_OK && bq_bulk_active < bq_bulk_cap))) pthread_cond_wait(&bq_c, &bq_m);
		int q = bq_head[0] ? 0 : bq_head[1] ? 1 : bq_head[2] && BQ_LOW_OK ? 2 : 3; BuildJob *j = bq_head[q];
		#undef BQ_LOW_OK
		if (!(bq_head[q] = j->next)) bq_tail[q] = 0;
		bq_low_active += q >= 2; bq_bulk_active += q == 3; bq_running++;
		pthread_mutex_unlock(&bq_m);
		if (j->is_pipe == 2) view_variant_build(&j->vj); else if (j->is_pipe) pipeline_build(&j->pj); else shader_build(&j->sj);
		const int pre = j->prebuild; free(j);
		pthread_mutex_lock(&bq_m); if (pre) bq_low--; if (q >= 2) { bq_low_active--; bq_bulk_active -= q == 3; pthread_cond_signal(&bq_c); } bq_running--; if (!--bq_inflight || !bq_running) pthread_cond_broadcast(&bq_idle); pthread_mutex_unlock(&bq_m);
	}
	return 0;
}
/* before exit(): no build starts any more and the running ones end, at most 5 s -- exit() destroys spirv-cross's statics, and a
 * worker inside it then crashed (a scripted test ending mid warm-up). The window's close is _exit: no destructors run there */
void gfx_gpu_builds_stop(void) {
	if (bq_workers <= 0) return;
	pthread_mutex_lock(&bq_m); bq_stopping = 1;
	struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 5;
	while (bq_running) if (pthread_cond_timedwait(&bq_idle, &bq_m, &ts)) break;
	pthread_mutex_unlock(&bq_m);
}
void gfx_gpu_builds_wait(void) {   /* until every queued build is done (a replay's RECOMP_GPU_ASYNC=1 measurement: how long the workers take) */
	pthread_mutex_lock(&bq_m); while (bq_inflight) pthread_cond_wait(&bq_idle, &bq_m); pthread_mutex_unlock(&bq_m);
}
static void bq_release(void) {   /* the waiting pipelines whose shaders are both done, into the queue (counted in bq_inflight already) */
	pthread_mutex_lock(&bq_m);
	for (BuildJob **pj = &bq_wait; *pj; ) {
		BuildJob *j = *pj;
		if ((j->pj.vse && __atomic_load_n(&j->pj.vse->pending, __ATOMIC_ACQUIRE)) || (j->pj.fse && __atomic_load_n(&j->pj.fse->pending, __ATOMIC_ACQUIRE))) { pj = &j->next; continue; }
		*pj = j->next; j->next = 0;
		const int q = j->low == 2 ? 3 : j->low ? 2 : 0;
		if (bq_tail[q]) bq_tail[q]->next = j; else bq_head[q] = j;
		bq_tail[q] = j; pthread_cond_signal(&bq_c);
	}
	pthread_mutex_unlock(&bq_m);
}
static int build_enqueue(BuildJob *src) {   /* 0: no worker -- the caller builds it */
	if (!bq_workers) {
		const char *e = getenv("RECOMP_GPU_ASYNC_THREADS"); long ncpu = plat_cpu_count();
		int n = e && *e ? atoi(e) : (int)(ncpu * 2 / 3); if (n < 1) n = 1; if (n > 8) n = 8;   /* frame_3408's 336 cold builds: 1 worker 20.8 s, 4 ~4.5 s, 8 ~2.3 s, 12 no faster (this 12-core Mac) */
		bq_workers = -1;
		for (int i = 0; i < n; i++) { pthread_t t; if (!pthread_create(&t, 0, build_worker, 0)) { pthread_detach(t); bq_workers = bq_workers < 0 ? 1 : bq_workers + 1; } }
		{ const char *r = getenv("RECOMP_SHADER_PREBUILD_RESERVE"); const int keep = r && *r ? atoi(r) : 2;
		  pthread_mutex_lock(&bq_m); bq_low_cap = bq_workers - keep < 1 ? 1 : bq_workers - keep;
		  if (__atomic_load_n(&prep_state, __ATOMIC_ACQUIRE) == PREP_CARD) bq_low_cap = bq_workers;   /* vc217 first-all card: no reserve */
		  pthread_mutex_unlock(&bq_m); }
		fprintf(stderr, "    gpu: shaders and pipelines build asynchronously on %d worker thread%s (RECOMP_GPU_ASYNC=0: on the render thread)\n", bq_workers, bq_workers == 1 ? "" : "s");
	}
	if (bq_workers < 0) return 0;
	BuildJob *j = malloc(sizeof *j); if (!j) return 0;
	*j = *src; j->next = 0; j->sj.async = j->pj.async = 1; j->prebuild = j->low;
	int q = j->low == 2 ? 3 : j->low ? 2 : j->is_pipe ? 0 : 1;
	pthread_mutex_lock(&bq_m);
	if (j->prebuild) bq_low++;
	if (j->is_pipe == 1 && ((j->pj.vse && __atomic_load_n(&j->pj.vse->pending, __ATOMIC_ACQUIRE)) || (j->pj.fse && __atomic_load_n(&j->pj.fse->pending, __ATOMIC_ACQUIRE)))) {
		j->next = bq_wait; bq_wait = j; bq_inflight++;   /* (checked under the lock shader_build's bq_release takes after clearing pending: none slips between) */
		pthread_mutex_unlock(&bq_m); return 1;
	}
	if (bq_tail[q]) bq_tail[q]->next = j; else bq_head[q] = j;
	bq_tail[q] = j; bq_inflight++;
	pthread_cond_signal(&bq_c);
	pthread_mutex_unlock(&bq_m);
	return 1;
}
static int shader_pending(const ShaderEntry *e) { return e && __atomic_load_n(&e->pending, __ATOMIC_ACQUIRE); }
/* a draw wants a build a shader recipe queued (low): to the front of its queue -- or, for a pipeline still waiting
 * in bq_wait, its own shaders, and it goes to the pipelines' queue when they're done (render thread) */
static void bq_promote_locked(ShaderEntry *e, struct PipeEntry *p) {
	for (int lq = 2; lq <= 3; lq++) {
		BuildJob *prev = 0;
		for (BuildJob *j = bq_head[lq]; j; prev = j, j = j->next) {
			if (e ? !(j->is_pipe == 0 && j->sj.e == e) : !(j->is_pipe == 1 && j->pj.p == p)) continue;
			if (prev) prev->next = j->next; else bq_head[lq] = j->next;
			if (bq_tail[lq] == j) bq_tail[lq] = prev;
			const int q = e ? 1 : 0; j->low = 0;
			j->next = bq_head[q]; bq_head[q] = j; if (!bq_tail[q]) bq_tail[q] = j;
			pthread_cond_signal(&bq_c);   /* (a worker held back by bq_low_cap takes it) */
			return;
		}
	}
	if (p) for (BuildJob *j = bq_wait; j; j = j->next) if (j->is_pipe == 1 && j->pj.p == p) {
		j->low = 0;
		if (j->pj.vse && j->pj.vse->low) { j->pj.vse->low = 0; bq_promote_locked(j->pj.vse, 0); }
		if (j->pj.fse && j->pj.fse->low) { j->pj.fse->low = 0; bq_promote_locked(j->pj.fse, 0); }
		return;
	}
}
static void bq_promote(ShaderEntry *e, struct PipeEntry *p) { pthread_mutex_lock(&bq_m); bq_promote_locked(e, p); pthread_mutex_unlock(&bq_m); }

/* ---------------------------------------------------------------- shader recipes
 * A first visit to an area builds its shaders and pipelines as the game first draws with them: seconds of "Compiling
 * shaders" at a Killzone door (2026-10-20), and each one is first-ever again after a translator change (usse_spirv.c) or on
 * a new machine. A recipe is what one of them is built from, less the program itself: the content hash of the game's GXP
 * (the program a draw uses is one the game registered with Sony's shader patcher, its bytes unchanged -- all 406 Killzone
 * drew with sat at registered addresses), for a fragment shader its vertex program's, the target's kind, the cube/snap/
 * point/framebuffer-blend variant, the units its dependent samplers read (usse_spirv_sa_read: the only SA entries a module
 * depends on), a vertex shader's fetch plan (UsseVfLayout); for a pipeline, the draw state get_pipeline reads. Not a byte
 * of the game, so a game's recipes ship with the port: packs/<title>/shaders.txt (RECOMP_SHADER_RECIPES_SHIPPED; `vitarecomp
 * recipes <title>` merges a player's into it).
 * Play records every shader and pipeline it creates (shader_cache/recipes.txt; RECOMP_SHADER_RECIPES=<file> elsewhere, =0
 * off). As the game registers each program -- at boot and on each level's load screen, before the level's first draws
 * (Killzone: frames 968-1018, draws from 1050) -- the recipes it completes are translated on the render thread, a slice of
 * each frame (RECOMP_SHADER_PREBUILD_MS, default 2), and compiled by the build workers behind every build a draw waits for;
 * a draw that reaches one still queued moves it to the front (bq_promote). In play only (gpu_async and a window, or
 * RECOMP_SHADER_RECIPES set): headless runs and replays are unchanged. RECOMP_SHADER_RECIPES_VERIFY=1: each prebuilt shader
 * a draw first uses is translated again from the draw's own inputs and the two modules compared; new records are logged.
 * The files: RECIPES_HEADER, then a line per record (the order doesn't matter; a merge is a sort -u):
 *   S <id> <v|f> <hash> <hash2> <kind> <cube_mask> <snap_mask> <points> <fzero> <SA unit entries: idx:unit,... | ->
 *     <fetch plan: n,npa,index_reg,instance_reg/stream,offset,stride,reg,fmt,comps,kind,dcomps,rawlen/... | ->
 *   P <vertex S id> <fragment S id> <get_pipeline's state: pipe_state's NPV fields>
 * where an S line's id is a hash of the rest of it (checked on load). */
static uint64_t hash_bytes(const void *p, size_t n);   /* (textures, below) */
#define RECIPES_HEADER "# ativ shader recipes 1"
#define NPV 26
typedef struct { uint64_t id; int is_frag, kind, points, fzero, nsa, has_vf, state; uint32_t hash, hash2, cube_mask, snap_mask; uint8_t sa_idx[32], sa_unit[32];
	UsseVfLayout vf; ShaderEntry *e; int pipes;
	uint64_t wkey; int wstate, wneed, wleft, wheld; ShaderEntry *we; } Recipe;   /* state: 0 waiting for its programs, 1 built (e), 2 passed over; pipes: its first PipeLink + 1; w*: the warm-up's (recipes_warm) */
typedef struct { int vs, fs, done; int32_t v[NPV]; uint64_t wkey; int wneed, wdone; } PipeRecipe;   /* vs/fs: Recipe indices */
typedef struct { int pipe, next; } PipeLink;
typedef struct { uint32_t hash, addr; int occ, nuse, use, fill; } RecipeProg;   /* a program the recipes name: where the game registered it (0 not yet), its recipes (rc.use[use .. use+nuse)) */
static struct {
	int state, fd;   /* state: 0 not loaded, 1 loaded (recording while fd >= 0), -1 off */
	Recipe *r; int nr; PipeRecipe *p; int np; PipeLink *l; int nl; int *use;
	RecipeProg *prog; uint32_t prog_cap;
	int *work; int nwork, work_at, work_cap, work_sorted;   /* recipes to try: their programs were just registered (tried in index order: the order play first used them) */
	uint32_t *reg; int nreg, reg_at, reg_cap;   /* registered programs not looked at yet (the render thread's copy of reg_q) */
	uint32_t (*preg)[2]; int npreg, preg_at, preg_cap;   /* registered programs no recipe names, for predict_registered: address and content hash */
	uint64_t burst_t0, t_render; int burst, regs, built_sh, built_pp, have, skipped, stale, built_pred;   /* a burst: the work a level's registrations started (built_pred: predict_registered's) */
	int used_sh, used_pp, verified, differ, recorded, too_many_sa, p_missed;
	int warm_phase, warm_at, warm_fd, w_keyed, w_missing, w_built, w_fail, w_sh, w_pp, w_need_sh, w_need_pp; uint32_t scratch[2]; uint64_t warm_t0, t_warm;   /* the warm-up (recipes_warm): phase 0 off, 1 waiting for the program index, 2 keys, 3 builds, 4 queued, 6 predicted shaders (predict_warm), 7 their builds queued, 5 done */
	int pred_at, p_frag, p_sh, p_warm, p_recorded, p_fail; uint64_t pred_t0;   /* the predicted shaders' pass */
	int all_marker_ok, all_marker_count; char all_fp[512];   /* vc217 first-all marker: fingerprint ok + program count it covered */
	int32_t pst[8][26]; int npst, p_pp, p_pp_warm, p_vert, p_vert_warm; ShaderEntry *stand_vs, *stand_fs;   /* predicted pipelines: states, stand-in vertex/fragment */
} rc = { .fd = -1, .warm_fd = -1 };
static const char *recipes_file(void) {   /* this machine's recipes: what play recorded */
	static char path[1100]; static int done;
	if (!done) {
		done = 1;
		const char *e = getenv("RECOMP_SHADER_CACHE"), *m = getenv("RECOMP_SHADER_RECIPES");
		const char *d = e ? (*e && strcmp(e, "0") ? e : 0) : "shader_cache";   /* (msl_cache_dir's) */
		if (m && *m && strcmp(m, "0") && strcmp(m, "1")) snprintf(path, sizeof path, "%s", m);
		else if (d && !(m && *m == '0')) { if (mkdir(d, 0755) && errno != EEXIST) return 0; snprintf(path, sizeof path, "%s/recipes.txt", d); }
	}
	return path[0] ? path : 0;
}
static int recipes_on(void) {
	static int v = -1;
	if (v < 0) { extern int window_active(void); const char *m = getenv("RECOMP_SHADER_RECIPES");
		v = gpu_async() && (window_active() || (m && *m && *m != '0')) && recipes_file() && !getenv("RECOMP_PROBE") && !getenv("RECOMP_GPU_DEBUG_FLAT"); }   /* play, or asked for (a headless test); a probe or the flat shaders aren't what a draw would build */
	return v;
}
static int recipes_verify(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_SHADER_RECIPES_VERIFY") != 0; return v; }
#define RC_SET (1 << 17)
#define WTAG_S (0x5753ull << 48)   /* (warm.txt's keys in the set: a shader module, a pipeline) */
#define WTAG_P (0x5750ull << 48)
static uint64_t rc_set[RC_SET]; static int rc_nset;   /* every record's key, loaded or written (open addressing; 0 empty) */
static uint64_t *rc_slot(uint64_t k) {
	k |= 1;
	for (uint32_t i = (uint32_t)(k ^ k >> 32) & (RC_SET - 1); ; i = (i + 1) & (RC_SET - 1)) if (!rc_set[i] || rc_set[i] == k) return &rc_set[i];
}
static int rc_set_add(uint64_t k) {   /* 1: new (0 too once the set is full: recording stops) */
	uint64_t *s = rc_slot(k); if (*s) return 0;
	if (rc_nset >= RC_SET * 3 / 4) { static int said; if (!said++) fprintf(stderr, "    gpu: shader recipes: %d records, no room for more: recording stops\n", rc_nset); return 0; }
	*s = k | 1; rc_nset++; return 1;
}
/* an S line's text after its id (rc_shader_text) and its id; 0 if it can't be written */
static uint64_t rc_shader_text(char *o, size_t n, const ShaderEntry *e, int is_frag, const uint8_t *idx, const uint8_t *unit, int nsa, const UsseVfLayout *vf) {
	int k = snprintf(o, n, "%c %08x %08x %d %08x %08x %d %d ", is_frag ? 'f' : 'v', e->hash, e->hash2, e->kind, e->cube_mask, e->snap_mask, e->points, e->fzero);
	if (!nsa) k += snprintf(o + k, n - k, "-");
	for (int i = 0; i < nsa && k < (int)n; i++) k += snprintf(o + k, n - k, "%s%x:%x", i ? "," : "", idx[i], unit[i]);
	if (!vf && k < (int)n) k += snprintf(o + k, n - k, " -");
	else if (k < (int)n) {
		k += snprintf(o + k, n - k, " %d,%d,%d,%d", vf->n, vf->npa, vf->index_reg, vf->instance_reg);
		for (int j = 0; j < vf->n && j < 32 && k < (int)n; j++) { const UsseVfAttr *a = &vf->a[j];
			k += snprintf(o + k, n - k, "/%u,%u,%u,%u,%u,%u,%u,%u,%u", a->stream, a->offset, a->stride, a->reg, a->fmt, a->comps, a->kind, a->dcomps, a->rawlen); }
	}
	return k < (int)n ? hash_bytes(o, (size_t)k) : 0;
}
/* The front face of every pipeline that takes a draw's cull_sdl (gfx_gpu_draw resolves it against this convention):
 * the draw's own, its visibility query's and its motion pass's must agree, or a query counts the faces the draw culls */
#define GXM_FRONT_FACE SDL_GPU_FRONTFACE_CLOCKWISE
static int32_t pipe_stencil_face(uint8_t front, uint8_t back, int two_sided) {
	return two_sided ? (int32_t)front | (int32_t)back << 8 | 1 << 16 : front;
}
static void pipe_state(const GfxDraw *d, int has_depth, int ckind, int depth_ok, int stencil_ok, int cull_sdl, int null_fs, int32_t v[NPV]) {   /* what get_pipeline builds from */
	const int32_t t[NPV] = { d->cull, cull_sdl, has_depth, ckind, depth_ok, stencil_ok, null_fs, d->depth_write, (int32_t)d->depth_func,
		pipe_stencil_face(d->stencil_func, d->back_stencil_func, d->two_sided_stencil),
		pipe_stencil_face(d->stencil_fail, d->back_stencil_fail, d->two_sided_stencil),
		pipe_stencil_face(d->depth_fail, d->back_depth_fail, d->two_sided_stencil),
		pipe_stencil_face(d->depth_pass, d->back_depth_pass, d->two_sided_stencil),
		d->stencil_cmask, d->stencil_wmask, d->fp_disabled,
		d->blend.present, d->blend.mask, d->blend.color_func, d->blend.alpha_func, d->blend.color_src, d->blend.color_dst, d->blend.alpha_src, d->blend.alpha_dst,
		d->depth_bias_factor, d->depth_bias_units };
	memcpy(v, t, sizeof t);
}
static void rc_write(const char *line, int n) {   /* one record, in one write (another game process may append too) */
	if (write(rc.fd, line, (size_t)n) != n) { fprintf(stderr, "    gpu: shader recipes: write failed (%s): recording stops\n", strerror(errno)); close(rc.fd); rc.fd = -1; return; }
	rc.recorded++;
}
static void recipes_load(void);   /* (below) */
/* get_shader made e (from these inputs): its recipe, recorded unless it's known */
static void recipe_note_shader(ShaderEntry *e, int is_frag, const uint32_t sa[256], const UsseVfLayout *vf) {
	if (!recipes_on()) return;
	recipes_load();
	uint32_t read[8]; usse_spirv_sa_read(read);   /* (the translation shader_new just did) */
	uint8_t idx[32], unit[32]; int nsa = 0;
	for (int i = 0; i < 256; i++) if (read[i >> 5] >> (i & 31) & 1) {
		if (nsa == 32) { rc.too_many_sa++; return; }   /* (never seen: a recipe would leave units out) */
		idx[nsa] = (uint8_t)i; unit[nsa++] = (uint8_t)sa[i];
	}
	char text[4096]; const uint64_t id = rc_shader_text(text, sizeof text, e, is_frag, idx, unit, nsa, vf);
	if (!id) return;
	e->rid = id;
	if (rc.fd >= 0 && rc_set_add(id)) {
		char line[4200]; const int n = snprintf(line, sizeof line, "S %016llx %s\n", (unsigned long long)id, text);
		rc_write(line, n);
		if (recipes_verify()) fprintf(stderr, "    gpu: recipes: new %s shader %#x hash %08x/%08x kind %d layout %08x\n", is_frag ? "fragment" : "vertex", e->addr, e->hash, e->hash2, e->kind, e->layout_hash);
	}
}
static void recipe_note_pipe(const GfxDraw *d, const ShaderEntry *vs, const ShaderEntry *fs, int has_depth, int ckind, int depth_ok, int stencil_ok, int cull_sdl, int null_fs) {
	if (!recipes_on() || rc.fd < 0 || !vs->rid || !fs->rid) return;   /* (a shader without a recipe) */
	int32_t v[NPV]; pipe_state(d, has_depth, ckind, depth_ok, stencil_ok, cull_sdl, null_fs, v);
	char line[512]; int n = snprintf(line, sizeof line, "P %016llx %016llx", (unsigned long long)vs->rid, (unsigned long long)fs->rid);
	for (int i = 0; i < NPV; i++) n += snprintf(line + n, sizeof line - n, " %d", v[i]);
	if (rc_set_add(hash_bytes(line, (size_t)n) ^ 0x5049ull << 48)) {
		n += snprintf(line + n, sizeof line - n, "\n"); rc_write(line, n);
		if (recipes_verify()) fprintf(stderr, "    gpu: recipes: new pipeline %08x/%08x kind %d\n", vs->hash, fs->hash, ckind);
	}
}

static uint32_t shader_bucket(uint32_t hash, uint32_t hash2, uint32_t layout_hash) { return (hash ^ hash2 * 0x9E3779B1u ^ layout_hash * 0x85EBCA6Bu) % SHADER_HASH; }
static ShaderEntry *shader_find(uint32_t hash, uint32_t hash2, int kind, uint32_t cube_mask, uint32_t snap_mask, uint32_t layout_hash, int pcf, int points, int fzero) {   /* pcf -1: the shadow filter setting's */
	for (int i = shader_head[shader_bucket(hash, hash2, layout_hash)]; i; i = shaders[i - 1].hnext) { ShaderEntry *x = &shaders[i - 1];
		if (x->hash == hash && x->hash2 == hash2 && x->kind == kind && x->cube_mask == cube_mask && x->snap_mask == snap_mask && x->layout_hash == layout_hash && x->points == points && x->fzero == fzero && x->motion == g_motion_draw
		    && x->pcf == (pcf >= 0 ? pcf : x->pcf_unit >= 0 && shadow_filter_want() ? 16 : 0)) { x->used = ++shader_clock; return x; } }
	return 0;
}
/* prog translated into e (its key fields set): the job that builds it (shader_enqueue), 0 if the translation failed */
static int shader_translate(ShaderEntry *e, const UsseProgram *prog, const UsseVertexLayout *vl, const UsseFragLayout *fl, const uint32_t sa_tex_unit[256], const UsseVfLayout *vf, ShaderJob *sj) {
	int smp_units[16], nsmp = 0;
	fetch_mode(); canon_vary_on();   /* (sets the translator's FRAGCOLOR mode and varying layout before its first module) */
	uint64_t tb0 = us_now();
	usse_spirv_set_pcf(e->pcf ? e->pcf_unit : -1, e->pcf); usse_spirv_set_points(e->points); usse_spirv_set_fetch_zero(e->fzero == USSE_FB_LERP_KEEP || e->fzero == USSE_FB_LERP_OVER || e->fzero == USSE_FB_LERP_ALL || e->fzero == USSE_FB_LERP_ASQ ? 2 : e->fzero ? 1 : 0); usse_spirv_set_motion(e->motion); usse_spirv_set_uniform_slim(uniform_slim_on());
	{ static long pf = -1; if (pf < 0) { const char *v = getenv("RECOMP_PROBE_FPROG"); pf = v ? (long)strtoul(v, 0, 16) : 0; } usse_spirv_set_probe_off(pf && (uint32_t)pf != e->addr); }   /* RECOMP_PROBE_FPROG=<hex addr>: probe that fragment program only, so the textures and framebuffer it reads stay real */
	SpirvModule m = usse_spirv_translate(prog, vl, fl, sa_tex_unit, 16, smp_units, &nsmp, e->kind < 0 ? 0 : e->kind, e->cube_mask, e->snap_mask, vf);
	usse_spirv_set_pcf(-1, 0); usse_spirv_set_points(0); usse_spirv_set_probe_off(0); usse_spirv_set_fetch_zero(0); usse_spirv_set_motion(0);
	uint64_t tb1 = us_now(); t_shader_xlate += tb1 - tb0;
	if (!m.ok) { fprintf(stderr, "    gpu: %#x: %s\n", e->addr, m.err); usse_spirv_free(&m); return 0; }
	{	/* RECOMP_SPIRV_DUMP=<folder>: every module this renderer translates, for spirv-val (as gfx_coverage.c's for the gate) */
		static const char *dir = (const char *)1; if (dir == (const char *)1) dir = getenv("RECOMP_SPIRV_DUMP");
		if (dir) { char path[512]; snprintf(path, sizeof path, "%s/%08x_%08x_%s.spv", dir, e->addr, (uint32_t)hash_bytes(m.words, 4 * (size_t)m.nwords), usse_is_fragment(prog) ? "frag" : "vert");
		           FILE *f = fopen(path, "wb"); if (f) { fwrite(m.words, 4, m.nwords, f); fclose(f); } }
	}
	int is_frag = usse_is_fragment(prog);
	e->fetch = m.frag_fetch; e->nldst = m.nldst_sa; e->frag_ldst_storage = m.frag_ldst_storage; e->pa_words = m.pa_words; memcpy(e->ldst_sa, m.ldst_sa, sizeof e->ldst_sa);
	for (int k = 0; k < e->nldst && k < 8; k++) e->ldst_extent[k] = usse_ldst_window_bytes(prog, e->ldst_sa[k] & 255);   /* Senran v9 exact-size LDST */
	e->nsmp = nsmp; memcpy(e->smp_units, smp_units, sizeof smp_units);
	e->spv_hash = hash_bytes(m.words, 4 * (size_t)m.nwords);
	*sj = (ShaderJob){ e, m, is_frag, nsmp + (m.frag_fetch == 1) + (is_frag && !m.frag_ldst_storage ? m.nldst_sa : 0), is_frag ? (m.nldst_sa ? 1 : 0) : (m.nldst_sa || vs_layout_uniform() ? 2 : 1), e->addr, tb0, tb1 - tb0, 0 };   /* the framebuffer copy is one more sampler, and a fragment program's target-backed LDST windows are sampled images; a framebuffer-fetch input is none */
	{ const uint64_t w[4] = { e->spv_hash, (uint64_t)sj->is_frag, (uint64_t)sj->nsmp, (uint64_t)sj->nsbuf }; e->wkey = hash_bytes(w, sizeof w); }   /* (its key in the shader recipes' warm.txt: the MSL cache's -- the module and its bindings) */
	return 1;
}
static void shader_enqueue(const ShaderJob *sj, int low) {   /* (the worker owns the module now) */
	BuildJob bj = { .low = low, .sj = *sj };
	sj->e->pending = 1;
	if (!gpu_async() || !build_enqueue(&bj)) shader_build(&bj.sj);
}
/* a new entry and its build (queued with gpu_async); low: a shader recipe's prebuild (bq_head[2]) */
static ShaderEntry *shader_new(uint32_t addr, const UsseProgram *prog, uint32_t hash, uint32_t hash2, const UsseVertexLayout *vl, const UsseFragLayout *fl, const uint32_t sa_tex_unit[256], int kind, uint32_t cube_mask, uint32_t snap_mask,
                               const UsseVfLayout *vf, uint32_t layout_hash, int pcf_unit, int pcf, int points, int fzero, int low) {
	ShaderEntry *e = 0;
	if (nshaders >= shader_cap()) e = shader_evict_slot();   /* Senran v36: bounded LRU reuse */
	if (!e) {
		if (nshaders >= MAXSHADER) { static int said; if (!said++) fprintf(stderr, "    gpu: the shader table is full (%d): new programs go to the software path\n", MAXSHADER); return 0; }
		e = &shaders[nshaders++];
	}
	if (!low) n_shader_builds++;
	if (trace_sync()) fprintf(stderr, "gpu trace: shader built for %#x hash %08x/%08x kind %d (%d so far)%s\n", addr, hash, hash2, kind, nshaders, low ? " (recipe)" : "");
	const uint32_t bucket = shader_bucket(hash, hash2, layout_hash);
	memset(e, 0, sizeof *e); e->hnext = shader_head[bucket]; shader_head[bucket] = (int)(e - shaders) + 1; e->addr = addr; e->hash = hash; e->hash2 = hash2; e->kind = kind; e->cube_mask = cube_mask; e->snap_mask = snap_mask; e->layout_hash = layout_hash; e->used = ++shader_clock;
	e->pcf_unit = pcf_unit; e->pcf = pcf; e->points = points; e->fzero = fzero; e->motion = g_motion_draw; e->low = e->prebuilt = low;
	ShaderJob sj;
	if (shader_translate(e, prog, vl, fl, sa_tex_unit, vf, &sj)) shader_enqueue(&sj, low);
	return e;
}
/* a draw's first use of a shader a recipe prebuilt (RECOMP_SHADER_RECIPES_VERIFY: the module its own inputs make, compared) */
static void recipe_used_shader(ShaderEntry *x, uint32_t addr, const UsseProgram *prog, const UsseVertexLayout *vl, const UsseFragLayout *fl, const uint32_t sa[256], const UsseVfLayout *vf) {
	x->prebuilt = 0; rc.used_sh++;
	if (!recipes_verify()) return;
	int smp_units[16], nsmp = 0;
	usse_spirv_set_pcf(x->pcf ? x->pcf_unit : -1, x->pcf); usse_spirv_set_points(x->points); usse_spirv_set_fetch_zero(x->fzero == USSE_FB_LERP_KEEP || x->fzero == USSE_FB_LERP_OVER || x->fzero == USSE_FB_LERP_ALL || x->fzero == USSE_FB_LERP_ASQ ? 2 : x->fzero ? 1 : 0); usse_spirv_set_uniform_slim(uniform_slim_on());
	SpirvModule m = usse_spirv_translate(prog, vl, fl, sa, 16, smp_units, &nsmp, x->kind < 0 ? 0 : x->kind, x->cube_mask, x->snap_mask, vf);
	usse_spirv_set_pcf(-1, 0); usse_spirv_set_points(0); usse_spirv_set_fetch_zero(0);
	const uint64_t h = m.ok ? hash_bytes(m.words, 4 * (size_t)m.nwords) : 0; usse_spirv_free(&m);
	rc.verified++; if (h != x->spv_hash) rc.differ++;
	fprintf(stderr, "    gpu: recipes: draw uses prebuilt %s shader %#x (%08x): %s module (%d of %d differ)\n", x->kind < 0 ? "vertex" : "fragment", addr, x->hash, h == x->spv_hash ? "the same" : "A DIFFERENT", rc.differ, rc.verified);
}

static ShaderEntry *get_shader(uint32_t addr, const UsseProgram *prog, const UsseProgram *vprog, const UsseVertexLayout *vl, const UsseFragLayout *fl, const uint32_t sa_tex_unit[256], int kind, uint32_t cube_mask, uint32_t snap_mask,
                               const UsseVfLayout *vf, uint32_t layout_hash) {   /* vf/layout_hash: a vertex program's GPU-side fetch plan (vf_plan), null/0 for the CPU packer's records (and fragment programs) */
	uint32_t hash = usse_program_hash(prog), hash2 = vprog && !canon_vary_on() ? usse_program_hash(vprog) : 0;
	const int target_kind_of_draw = kind;
	usse_spirv_key(prog, fl, sa_tex_unit, &kind, &cube_mask, &snap_mask);   /* (only what changes the module: one shader for the variants that don't) */
	static int native_off = -1; if (native_off < 0) native_off = getenv("RECOMP_NATIVE_OFF") != 0;   /* (diagnostic: the declared type, as before 779edd7) */
	if (kind >= 0 && fl && fl->native_color && !native_off && usse_native_bits(prog, addr))   /* NATIVECOLOR: the surface's own bits in and out (usse.h) -- the target's kind and the variant's register format matter */
	{	kind = USSE_KIND_NATIVE | (usse_native_raw32(prog, addr) ? USSE_KIND_RAW32 : 0) | (target_kind_of_draw & 0xff);
		static int nl = -1; if (nl < 0) nl = getenv("RECOMP_NATIVE_LOG") != 0;
		if (nl) { static uint32_t seen[256]; static int ns; int s = 0; for (int i = 0; i < ns; i++) s |= seen[i] == addr; if (!s && ns < 256) { seen[ns++] = addr; fprintf(stderr, "    gpu: NATIVECOLOR fragment %#x kind %#x%s\n", addr, kind, fl->frag_color_used ? " (reads the framebuffer)" : ""); } }
	}
	int pcf_unit = kind >= 0 ? shadow_unit(addr, hash) : -1, pcf = pcf_unit >= 0 && shadow_filter_want() ? 16 : 0;   /* (fragment programs: kind is the target's) */
	ShaderEntry *x = shader_find(hash, hash2, kind, cube_mask, snap_mask, layout_hash, pcf, g_points_draw, g_fzero_draw);
	if (x) {
		if (x->prebuilt) recipe_used_shader(x, addr, prog, vl, fl, sa_tex_unit, vf);
		if (x->low) { x->low = 0; if (shader_pending(x)) bq_promote(x, 0); }
		return x;
	}
	ShaderEntry *e = shader_new(addr, prog, hash, hash2, vl, fl, sa_tex_unit, kind, cube_mask, snap_mask, vf, layout_hash, pcf_unit, pcf, g_points_draw, g_fzero_draw, 0);
	if (e && !e->motion && (shader_pending(e) || e->ok)) recipe_note_shader(e, usse_is_fragment(prog), sa_tex_unit, vf);   /* (motion variants aren't recorded: the motion pass is a setting) */
	if (e && kind >= 0 && rc.warm_phase == 5 && rc.p_frag && e->wkey && !*rc_slot(e->wkey ^ WTAG_S)) {   /* a fragment shader neither predicted nor built before, after the predicted pass: say how it differs */
		static uint32_t told[256]; static int ntold; int seen = 0;
		for (int i = 0; i < ntold; i++) seen |= told[i] == hash;
		rc.p_missed++;
		if (!seen) {
			if (ntold < 256) told[ntold++] = hash;
			UsseDraw d; memset(&d, 0, sizeof d); usse_setup_registers(prog, &d, 0, 0);
			uint32_t sa[256]; for (int i = 0; i < 256; i++) sa[i] = d.sa_unit[i] ? d.sa_unit[i] - 1u : d.sa[i].u;
			const uint32_t pcube = usse_spirv_predict_cube(prog, fl, sa);
			uint32_t rd[8]; usse_spirv_sa_read(rd);   /* (the entries shader_new's translation read: its samplers) */
			int sa_differ = 0; for (int i = 0; i < 256; i++) sa_differ += (rd[i >> 5] >> (i & 31) & 1) && (sa[i] & 0xFF) != (sa_tex_unit[i] & 0xFF);
			fprintf(stderr, "    gpu: predicted shaders: fragment %#x (%08x) drawn in a variant not predicted -- kind %d, cube %#x (predicted %#x), snap %#x, points %d, fzero %d, %d of its samplers not where its own tables put them; built now and recorded for next time\n",
			        addr, hash, kind, cube_mask, pcube, snap_mask, g_points_draw, g_fzero_draw, sa_differ);
		}
	}
	return e;
}

/* ---------------------------------------------------------------- textures */
typedef struct { uint32_t addr, format, width, height, palette; int layout; int stale, bc;   /* palette: a P4/P8 texture's (GfxTexture.palette): the same indices under another palette are another texture */
 uint64_t used, checked_frame; SDL_GPUTexture *tex; SDL_GPUSampler *samp[4][2][3][3];
	const void *view_src; uint64_t view_gen; int view_depth; SDL_GPUTextureFormat vfmt; int vfilt, vlinear, vrrep;   /* vrrep (Senran v25): R32 view, guest swizzle RRR1, consumer expands */   /* a view (see target_view): built from this render target / depth entry at that generation; vfmt: its texture's format (RECOMP_GPU_VIEW_FAST's view_format), vfilt: linear-filtered; vlinear: of an sRGB target -- samples give decoded values, as the target itself does */
	/* change detection (see get_texture): the guest bytes the decode reads, [addr, addr+span); a
	 * content hash per host page of them; the guest write clock when the pages were last checked
	 * (guestwatch.h); hot: rewritten so much every frame that it is hashed once a frame instead of
	 * watched (streak/calm count the frames towards and back out of that); full: the next check
	 * re-hashes every page (and closes them again); nchk: re-checks in frame chk_frame */
	uint32_t span, wclock, nph; uint64_t *ph; int hot, streak, calm, full, nchk; uint64_t big_frame, chk_frame;
	uint64_t chash; int levels; uint64_t bytes; int rep; uint32_t rbytes;   /* rbytes: that replacement's own size (pack_bytes) */   /* rep: e->tex is a texture pack's replacement (texpack.c), not the game's bytes */
	uint8_t yuv_gpu;   /* Senran v13: e->tex was made SAMPLER|COLOR_TARGET for the GPU YUV conversion (upload_texture_yuv); a tex made any other way must be remade before that pass can write it */
	uint64_t view_frame;   /* Senran v75: gpu_frame_no+1 a view was last handed out (view_entry/mip_view); the idle sweep releases tex past RECOMP_TARGET_AUX_IDLE_FRAMES, identity kept for recreation */
	uint8_t sx, sy; } TexEntry;   /* sx, sy: a view's scale in quarter units (render_scale.h: 0.5x = 2, 1x = 4, 1.5x = 6; its source's: target_scale) */   /* chash/levels: the uploaded bytes' hash over the whole span and its mip count (get_texture: a texture that moved) */   /* samp[min][mag][addrmode_u][addrmode_v]; layout: GfxTexture's (3 = cube: a 6-layer cube texture) */
/* The texture table: up to MAXTEX entries and tex_budget() bytes of GPU textures (an estimate per entry, TexEntry.bytes), the
 * least recently used one replaced past either. It was a fixed 512 entries: a Killzone area that samples more than that a
 * frame thrashed it -- least-recently-used order evicts exactly what the next frame needs first, so the same 277 textures
 * were decoded and uploaded as new again every frame (250-435 a frame, 47-84 ms; 20-44 fps for 40 s, 2026-10-20). A
 * session's textures came to ~850 MB at most if all were kept. tex_index: the slot last found for an (address, format,
 * size) hash, checked against the entry on use -- a bind no longer scans the table. */
#define MAXTEX 4096
static void tex_release_samplers(TexEntry *e);
static TexEntry textures[MAXTEX]; static int ntextures; static uint64_t tex_clock, tex_bytes;
/* vc215 perf: 4-way set-associative hint index (tex_index.h) -- the old
 * direct-mapped hint made two hot textures sharing a slot rescan the
 * whole table on every bind. Counters separate hint hits from scans in
 * the record-stats line (texhash_ms attribution). */
static uint16_t tex_index[TEX_INDEX_SETS][TEX_INDEX_WAYS];   /* slot + 1, 0 none */
static uint64_t n_texidx_hit, n_texidx_scan, n_texidx_scan_entries;
static int tex_index_4way(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_TEX_INDEX_4WAY"); v = !(e && *e == '0'); } return v; }
static uint32_t tex_key(const GfxTexture *t) {
	return t->data * 0x9E3779B1u ^ t->format * 0x85EBCA77u ^ (t->width << 16 | t->height) * 0xC2B2AE3Du;
}
static uint64_t tex_budget(void) {   /* v146: setting texture_budget_mb (in-game Performa lanjutan + launcher, nilai sama) live via settings_gen; env menang */
	extern int settings_int(const char *, int); extern unsigned settings_gen(void);
	static uint64_t b; static unsigned gen;
	unsigned g = settings_gen();
	if (b && g == gen) return b;
	/* setting menang atas env launcher (env diisi dari setting yang sama
	 * saat start; in-game harus bisa mengubah live) */
	int mb = settings_int("texture_budget_mb", 256);   /* default 256 MB semua perangkat; nilai tersimpan (termasuk 512) menang, clamp pilihan 160..512 */
	if (mb < 160) mb = 160; if (mb > 512) mb = 512;
	b = (uint64_t)mb << 20; gen = g;
	fprintf(stderr, "    gpu: texture cache budget aktif %d MB (texture_budget_mb, default 256; nilai tersimpan menang)\n", mb);
	return b;
}
/* ANDROID-PERF-06 (tex_caps.h): the replacements' own bytes, apart from tex_bytes, which charges every entry by the game
 * texture's size. Over the budget, the least recently used replaced entry not bound in this frame or the one before goes
 * (its next bind loads it again); with none left, the new replacement is refused and the game's own texture uploaded --
 * so a frame whose replacements don't fit doesn't reload them from the pack every frame. */
static uint64_t pack_bytes, tex_frame_clock[2];   /* tex_clock at the last two presents, the older first */
static const TexCaps *tex_caps(void) {   /* read once, at the first replacement: the device is made by then (vk_vendor_id) */
	static TexCaps c; static int init;
	if (init) return &c;
	init = 1;
	extern const char *settings_str(const char *, const char *, char *, int);
	char s[96], b[96]; int android = 0;
#ifdef __ANDROID__
	android = 1;
#endif
	const int ram = SDL_GetSystemRAM();
	c = tex_caps_plan(android, vk_vendor_id, ram > 0 ? (uint32_t)ram : 0, getenv("RECOMP_TEXPACK_MAX_SIZE"), settings_str("texpack_max_size", "", s, sizeof s),
	                  getenv("RECOMP_TEXPACK_BUDGET_MB"), settings_str("texpack_budget_mb", "", b, sizeof b));
	if (c.max_side || c.budget_mb) fprintf(stderr, "    texpack: longest side %u px, replacement budget %u MiB (0: none; RAM %d MiB, GPU vendor 0x%x; RECOMP_TEXPACK_MAX_SIZE, RECOMP_TEXPACK_BUDGET_MB)\n", c.max_side, c.budget_mb, ram, vk_vendor_id);
	return &c;
}
static void pack_release(TexEntry *e) { pack_bytes -= e->rbytes; e->rbytes = 0; }
static void pack_drop(TexEntry *x) {   /* a replaced entry's GPU objects go; its emptied slot (address 0, never used) is the first one reused when the cache is full */
	batch_retire(x->tex, "texture released");
	tex_release_samplers(x);
	if (x->tex) SDL_ReleaseGPUTexture(gpu(), x->tex);
	pack_release(x); tex_bytes -= x->bytes; free(x->ph);
	memset(x, 0, sizeof *x);
}
static int pack_admit(const TexEntry *self, uint64_t bytes) {   /* room for a replacement of this size? */
	const uint32_t budget = tex_caps()->budget_mb;
	while (tex_caps_over(pack_bytes, bytes, budget)) {
		TexEntry *v = 0;
		for (int i = 1; i < ntextures; i++) { TexEntry *x = &textures[i]; if (x != self && x->rbytes && x->used <= tex_frame_clock[0] && (!v || x->used < v->used)) v = x; }
		if (!v) return 0;
		pack_drop(v);
	}
	return 1;
}
/* a content hash over eight independent 64-bit lanes, 64 bytes an iteration: 23 GB/s on this Mac
 * against 3.5 for the single-lane hash it replaces (each lane's multiply chain is the bound, so
 * more lanes run in parallel). Any difference in one word changes its lane's state for good (every
 * step after it is a bijection of the state); lanes fold together at the end. */
#define HASH_STEP(h, w) do { h = (h ^ (w)) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; } while (0)
static uint64_t hash_bytes(const void *p, size_t n) {
	const uint8_t *b = p; size_t i = 0;
	uint64_t h0 = 0x243F6A8885A308D3ull ^ n, h1 = 0x13198A2E03707344ull, h2 = 0xA4093822299F31D0ull, h3 = 0x082EFA98EC4E6C89ull,
	         h4 = 0x452821E638D01377ull, h5 = 0xBE5466CF34E90C6Cull, h6 = 0xC0AC29B7C97C50DDull, h7 = 0x3F84D5B5B5470917ull;
	for (; i + 64 <= n; i += 64) {
		uint64_t w[8]; memcpy(w, b + i, 64);
		HASH_STEP(h0, w[0]); HASH_STEP(h1, w[1]); HASH_STEP(h2, w[2]); HASH_STEP(h3, w[3]);
		HASH_STEP(h4, w[4]); HASH_STEP(h5, w[5]); HASH_STEP(h6, w[6]); HASH_STEP(h7, w[7]);
	}
	for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, b + i, 8); HASH_STEP(h0, w); }
	for (; i < n; i++) HASH_STEP(h1, b[i]);
	uint64_t h = h0;
	HASH_STEP(h, h1); HASH_STEP(h, h2); HASH_STEP(h, h3); HASH_STEP(h, h4); HASH_STEP(h, h5); HASH_STEP(h, h6); HASH_STEP(h, h7);
	return h;
}
static uint64_t gpu_frame_no;   /* counts presents: an unwatched texture's content is checked once per frame (see get_texture) */

/* Senran v99 stage 0/1 mapped buffer. Stage 0 counters are always on (plain
 * increments on paths already touching the bytes). Stage 1 caches ONE safest
 * type first: verbatim guest index buffers of GPU-fetch triangle/edge draws.
 * Key = guest address + byte size + element size + 128-bit content hash (the
 * hash is the generation; no mprotect). Clean hit = bind the persistent
 * SDL_GPU index buffer, no ring memcpy/upload. Miss/dirty = upload once into
 * its own buffer. Any failure/budget pressure = old index ring, same picture.
 * Gate: setting mapped_cache (Display, default OFF for same-build A/B);
 * RECOMP_MAPPED_CACHE=0/1 wins. Budget RECOMP_MAPPED_INDEX_CACHE_MB (def 8).
 * Eviction: LRU, but never an entry used in the last 8 presented frames, so a
 * pending batch / in-flight submit cannot lose its buffer. Toggling off only
 * stops new use; entries stay resident until evicted/restart (bounded). */
static MappedBufferStats mapped_stats;
/* Senran v106 uniform BDA-equivalent: SDL_GPU buffers are opaque (no
 * VkBuffer/device address exposed), so true BDA is impossible without
 * replacing SDL's device. Closest safe slice: persistent split uniform
 * shadow in shader layout -- SA (1024B, slot0) and tail (vertex 512B /
 * fragment 256B without stream[16], slot1) pushed independently, each
 * skipped when unchanged vs previous issued draw. RECOMP_UNIFORM_SLIM=0
 * restores exact v105 single 1536B block (fallback counter). */
static void uniform_push_note(uint32_t bytes){mapped_stats.push_uniform_count++;mapped_stats.push_uniform_bytes+=bytes;mapped_stats.memcpy_uniform+=bytes;mapped_stats.upload_uniform+=bytes;}
static int uniform_push(SDL_GPUCommandBuffer*cmd,int frag,int base_slot,const UsseDrawUniforms*cur,const UsseDrawUniforms*last){
 /* vc202 gpu-record: ~570 calls/frame crowded, vu push every draw; the two
  * plat_now_us() were unconditional production cost for a log counter.
  * Time only in a diagnostic session (record_stats_on, cached); the
  * mapped line's uni rec reads 0 in production, output identical. */
 uint64_t t0=record_stats_on()?plat_now_us():0; int pushed=0;
 if(!uniform_slim_on()){
   if(!last||memcmp(last,cur,sizeof*cur)){ if(frag)SDL_PushGPUFragmentUniformData(cmd,(uint32_t)base_slot,cur,sizeof*cur); else SDL_PushGPUVertexUniformData(cmd,(uint32_t)base_slot,cur,sizeof*cur); uniform_push_note(sizeof*cur); pushed=1; }
   mapped_stats.uniform_bda_fallback++; if(t0)mapped_stats.uniform_recording_us+=plat_now_us()-t0; return pushed;
 }
 int sa_diff=!last||memcmp(last->sa,cur->sa,1024);
 if(sa_diff){ if(frag)SDL_PushGPUFragmentUniformData(cmd,(uint32_t)base_slot,cur->sa,1024); else SDL_PushGPUVertexUniformData(cmd,(uint32_t)base_slot,cur->sa,1024); uniform_push_note(1024); pushed=1; }
 else mapped_stats.uniform_bda_bytes_avoided+=1024;
 if(!frag){
   const uint8_t*ct=(const uint8_t*)cur+1024,*lt=last?(const uint8_t*)last+1024:0;
   if(!last||memcmp(lt,ct,512)){ SDL_PushGPUVertexUniformData(cmd,(uint32_t)base_slot+1,ct,512); uniform_push_note(512); pushed=1; }
   else mapped_stats.uniform_bda_bytes_avoided+=512;
 }else{
   /* fragment tail 256B: viewport/win/tex/vfetch (176B) + lod_bias/rrep, stream dropped */
   int diff=!last||memcmp((const uint8_t*)last+1024,(const uint8_t*)cur+1024,176)||memcmp(last->lod_bias,cur->lod_bias,64)||memcmp(last->tex_rrep,cur->tex_rrep,16);
   if(diff){ uint8_t tail[256]; memcpy(tail,(const uint8_t*)cur+1024,176); memcpy(tail+176,cur->lod_bias,64); memcpy(tail+240,cur->tex_rrep,16); SDL_PushGPUFragmentUniformData(cmd,(uint32_t)base_slot+1,tail,256); uniform_push_note(256); pushed=1; }   /* tail built only when pushed: fu same ~197/frame crowded (vc202 log) copied 256B for nothing */
   else mapped_stats.uniform_bda_bytes_avoided+=256;
   mapped_stats.uniform_bda_bytes_avoided+=256; /* stream[16] never pushed for fragment */
 }
 mapped_stats.uniform_bda_hit++; if(t0)mapped_stats.uniform_recording_us+=plat_now_us()-t0; return pushed;
}
static uint32_t mapped_protect(uint32_t addr,uint32_t bytes){ mapped_stats.protect_calls++; mapped_stats.protect_pages+=(bytes+4095)/4096; return gwatch_protect(addr,bytes); }

/* Senran v103: within-batch exact dedup of verbatim vertex/index ring
 * copies (ring_dedup.h): a repeated large guest stream/index buffer in
 * the same batch reuses the ring snapshot after an exact memcmp, skipping
 * its memcpy and the ring space (hence upload span) it would have taken.
 * Reset at every batch flush. REJECTED as default in v104: T612 log
 * 2026-12-17 showed the memcmp cost 2.7-6.8 ms/frame crowded, worse
 * stutter (Nelliel), outweighing the copy saved. Default OFF, opt-in
 * RECOMP_RING_DEDUP=1 only; when off the gate short-circuits before any
 * table/memcmp work and the dedup counters read 0. Do not re-enable by
 * default without a cheaper-than-memcmp validation. */
static RingDedup ring_dedup_tab;
static int ring_dedup_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_RING_DEDUP"); v = (e && *e == '1'); } return v; }
#define RING_DEDUP_VTX_MIN 16384u
#define RING_DEDUP_IDX_MIN 4096u
/* Reused ring offset for these exact guest bytes, or -1. snapshot = the
 * ring transfer buffer's mapped base. */
static int64_t ring_dedup_lookup(int kind, uint32_t src, uint32_t bytes, int isize, const uint8_t *snapshot) {
	if (!ring_dedup_on() || !snapshot) return -1;
	const RingDedupEntry *e = ring_dedup_find(&ring_dedup_tab, src, bytes, kind, isize);
	if (!e) return -1;
	uint64_t t0 = plat_now_us();   /* not us_now: that is 0 unless GPU timers are on */
	int eq = memcmp(G(src), snapshot + e->ring_off, bytes) == 0;
	mapped_stats.dedup_cmp++; mapped_stats.dedup_cmp_us += plat_now_us() - t0;
	if (!eq) return -1;
	mapped_stats.dedup_hit++; mapped_stats.dedup_bytes += bytes;
	return e->ring_off;
}
#define MAPPED_INDEX_ENTRIES 256 /* v106 tuning (was 512) */
typedef struct { SDL_GPUBuffer *buf; uint32_t addr, bytes, alloc; int isize; uint64_t h0, h1, used, last_frame; uint32_t wclock; int gen; } MappedIndexEntry; /* v105: guestwatch generation */
static MappedIndexEntry mapped_index[MAPPED_INDEX_ENTRIES];
static struct{uint32_t addr,bytes;int isize;uint64_t fp;} mapped_index_seen[MAPPED_INDEX_ENTRIES]; /* v106 second-sighting admission, no protect on first */
static uint64_t mapped_index_clock, mapped_index_bytes;
static SDL_GPUTransferBuffer *mapped_index_xfer;
int mapped_cache_default(void) { /* Nelliel: default ON di semua HP fresh/reset; pilihan tersimpan/env tetap menang */
	return 1; }
static int mapped_cache_on(void) {
	extern int settings_int(const char *, int); extern unsigned settings_gen(void);
	static int cached = -1; static unsigned gen;
	unsigned g = settings_gen();
	if (cached >= 0 && g == gen) return cached;
	const char *e = getenv("RECOMP_MAPPED_CACHE");
	cached = e && *e ? *e != '0' : settings_int("mapped_cache", mapped_cache_default()) != 0;
	gen = g; return cached;
}
static uint32_t mapped_cache_budget(void) {
	static uint32_t v; if (!v) { const char *e = getenv("RECOMP_MAPPED_INDEX_CACHE_MB");
		int mb = e ? atoi(e) : 2; /* v106 budget 2MiB (was 8; actual ~1.1MiB total cache) */ if (mb < 1) mb = 1; if (mb > 32) mb = 32; v = (uint32_t)mb << 20; }
	return v;
}
static uint32_t mapped_vtx_count_kb(uint32_t *kb);
void gfx_gpu_mapped_stats(MappedBufferStats *out) {
	*out = mapped_stats;
	out->cache_on = (uint32_t)mapped_cache_on();
	out->cache_kb = (uint32_t)(mapped_index_bytes >> 10);
	out->cache_budget_kb = mapped_cache_budget() >> 10;
	uint32_t n = 0; for (int i = 0; i < MAPPED_INDEX_ENTRIES; i++) if (mapped_index[i].buf) n++;
	out->cache_entries = n;
	{ uint32_t kb; out->vtx_entries = mapped_vtx_count_kb(&kb); out->vtx_kb = kb; }
}
static void mapped_note_size(uint32_t bytes) {
	if (bytes < MAPPED_CACHE_SMALL_BYTES) { mapped_stats.small_count++; mapped_stats.small_bytes += bytes; }
	else { mapped_stats.large_count++; mapped_stats.large_bytes += bytes; }
}
/* Returns the persistent buffer for these exact index bytes, or 0 to use the ring. */
static SDL_GPUBuffer *mapped_index_get(uint32_t addr, const void *src, uint32_t bytes, int isize) {
	if (!mapped_cache_on() || !mapped_cache_candidate(bytes)) return 0;
	/* v105 stage 3: generation validation via guestwatch page clocks --
	 * no full-content hash on a clean hit (the hash cost ate the saving
	 * on T612 and was 0.68 ms/frame on T820 v99). Dirty/miss still hashes
	 * once for the fallback key; gwatch off = exact old hash path. */
	int gen_dirty_flag = 0;
	if (gwatch_on()) for (int i = 0; i < MAPPED_INDEX_ENTRIES; i++) {
		MappedIndexEntry *e = &mapped_index[i];
		if (!e->buf || !e->gen || e->addr != addr || e->bytes != bytes || e->isize != isize) continue;
		uint32_t since = e->wclock;
		if (gwatch_unchanged(addr, bytes, &since)) {
			e->wclock = since; e->used = ++mapped_index_clock; e->last_frame = gpu_frame_no;
			mapped_stats.cache_hit++; mapped_stats.clean_reuse++; mapped_stats.clean_bytes += bytes;
			mapped_stats.gen_hit++; mapped_stats.gen_hash_avoided_bytes += bytes;
			return e->buf;
		}
		mapped_stats.gen_dirty++; gen_dirty_flag = 1; e->gen = 0; break;
	}
	uint64_t t0 = us_now(), h0, h1;
	mapped_cache_hash(src, bytes, &h0, &h1);
	mapped_stats.hash_us += us_now() - t0;
	int dirty = 0;
	for (int i = 0; i < MAPPED_INDEX_ENTRIES; i++) {
		MappedIndexEntry *e = &mapped_index[i];
		if (!e->buf || e->addr != addr || e->bytes != bytes || e->isize != isize) continue;
		if (mapped_cache_key_eq(e->addr, e->bytes, e->isize, e->h0, e->h1, addr, bytes, isize, h0, h1)) {
			if (gen_dirty_flag) { mapped_stats.false_dirty++; if (gwatch_on()) { e->wclock = mapped_protect(addr, bytes); e->gen = 1; } }
			e->used = ++mapped_index_clock; e->last_frame = gpu_frame_no;
			mapped_stats.cache_hit++; mapped_stats.clean_reuse++; mapped_stats.clean_bytes += bytes;
			return e->buf;
		}
		dirty = 1;
	}
	if (dirty) { mapped_stats.dirty++; mapped_stats.dirty_bytes += bytes; }
	mapped_stats.cache_miss++;
	if (!dirty) { /* v106: second identical sampled fingerprint before protect/alloc */
		uint64_t fp = mapped_cache_fingerprint(src, bytes); int si = -1, sf = -1;
		for (int i = 0; i < MAPPED_INDEX_ENTRIES; i++) { if (!mapped_index_seen[i].bytes) { if (sf < 0) sf = i; continue; }
			if (mapped_index_seen[i].addr == addr && mapped_index_seen[i].bytes == bytes && mapped_index_seen[i].isize == isize) si = i; }
		if (si < 0) { int i = sf >= 0 ? sf : (int)(mapped_index_clock % MAPPED_INDEX_ENTRIES);
			mapped_index_seen[i] = (typeof(mapped_index_seen[i])){addr, bytes, isize, fp}; return 0; }
		if (mapped_index_seen[si].fp != fp) { mapped_index_seen[si].fp = fp; return 0; }
	}
	/* Make room: free slot first, else evict LRU entries old enough to be safe. */
	while (mapped_index_bytes + bytes > mapped_cache_budget()) {
		MappedIndexEntry *victim = 0;
		for (int i = 0; i < MAPPED_INDEX_ENTRIES; i++) {
			MappedIndexEntry *e = &mapped_index[i];
			if (!e->buf || e->last_frame + 8 >= gpu_frame_no) continue;
			if (!victim || e->used < victim->used) victim = e;
		}
		if (!victim) { mapped_stats.cache_fallback++; return 0; }
		SDL_ReleaseGPUBuffer(gpu(), victim->buf);
		mapped_index_bytes -= victim->alloc;
		memset(victim, 0, sizeof *victim);
		mapped_stats.cache_evict++;
	}
	MappedIndexEntry *slot = 0;
	for (int i = 0; i < MAPPED_INDEX_ENTRIES; i++) if (!mapped_index[i].buf) { slot = &mapped_index[i]; break; }
	if (!slot) {   /* table full: evict the oldest safe entry */
		for (int i = 0; i < MAPPED_INDEX_ENTRIES; i++) {
			MappedIndexEntry *e = &mapped_index[i];
			if (e->last_frame + 8 >= gpu_frame_no) continue;
			if (!slot || e->used < slot->used) slot = e;
		}
		if (!slot) { mapped_stats.cache_fallback++; return 0; }
		SDL_ReleaseGPUBuffer(gpu(), slot->buf);
		mapped_index_bytes -= slot->alloc;
		memset(slot, 0, sizeof *slot);
		mapped_stats.cache_evict++;
	}
	uint32_t alloc = (bytes + 3u) & ~3u;
	SDL_GPUBufferCreateInfo bci = { .usage = SDL_GPU_BUFFERUSAGE_INDEX, .size = alloc };
	SDL_GPUBuffer *buf = SDL_CreateGPUBuffer(gpu(), &bci);
	if (!buf) { mapped_stats.cache_fallback++; return 0; }
	if (!mapped_index_xfer) {
		SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = MAPPED_CACHE_MAX_BYTES };
		mapped_index_xfer = SDL_CreateGPUTransferBuffer(gpu(), &xci);
	}
	/* v100: cycle=true is required. SDL's Vulkan backend tracks the active
	 * transfer backing in the copy command buffer; cycling gives this miss a
	 * different backing while an earlier copy is still in flight. With
	 * cycle=false successive misses overwrote the same mapped bytes before
	 * the GPU copied them, corrupting cached index buffers (giant triangles
	 * on T612). */
	void *dst = mapped_index_xfer ? SDL_MapGPUTransferBuffer(gpu(), mapped_index_xfer, true) : 0;
	if (!dst) { SDL_ReleaseGPUBuffer(gpu(), buf); mapped_stats.cache_fallback++; return 0; }
	uint32_t wclock = gwatch_on() ? mapped_protect(addr, bytes) : 0; /* before reading bytes */
	memcpy(dst, src, bytes);
	if (alloc > bytes) memset((uint8_t *)dst + bytes, 0, alloc - bytes);
	mapped_stats.memcpy_index += bytes;
	SDL_UnmapGPUTransferBuffer(gpu(), mapped_index_xfer);
	uint64_t tu0 = us_now();
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
	if (!cmd) { SDL_ReleaseGPUBuffer(gpu(), buf); mapped_stats.cache_fallback++; return 0; }
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTransferBufferLocation sl = { .transfer_buffer = mapped_index_xfer, .offset = 0 };
	SDL_GPUBufferRegion rg = { .buffer = buf, .offset = 0, .size = alloc };
	SDL_UploadToGPUBuffer(cp, &sl, &rg, false);
	SDL_EndGPUCopyPass(cp);
	SDL_SubmitGPUCommandBuffer(cmd);   /* queue order: lands before the batch that binds it */
	mapped_stats.cache_upload_us += us_now() - tu0;
	mapped_stats.upload_index += alloc;
	slot->buf = buf; slot->addr = addr; slot->bytes = bytes; slot->alloc = alloc; slot->isize = isize;
	slot->h0 = h0; slot->h1 = h1; slot->used = ++mapped_index_clock; slot->last_frame = gpu_frame_no;
	slot->wclock = wclock; slot->gen = gwatch_on();
	mapped_index_bytes += alloc;
	return buf;
}
/* ---- Senran v102 stage 2: persistent vertex-stream bundles (same gate).
 * Crowded T612 copies 3.1-6.6 MB/frame of vertex streams vs 0.5-0.8 index,
 * so index-only caching could not win. A bundle = one GPU-fetch draw's
 * verbatim streams packed exactly as the ring packs them (word-aligned,
 * +1 word pad), in a persistent GRAPHICS_STORAGE_READ buffer bound at
 * slot 0 instead of the ring; vu.stream offsets become bundle offsets.
 * Admission is deliberately strict so dynamic skinning/effects cannot
 * create a buffer+submit per draw: total >= 16 KiB, <= 1 MiB, and the
 * exact layout+128-bit content hash must be seen a SECOND time before a
 * buffer is created (first sighting only records the key). Every later
 * use re-hashes (the hash is the generation; no mprotect), so a mutated
 * stream can never be served stale. Budget 16 MiB, LRU with the same
 * 8-frame guard as the index cache; any failure = ring, same picture. */
#define MAPPED_VTX_ENTRIES 128 /* v106 tuning (was 256) */
#define MAPPED_VTX_MIN_BYTES 32768u /* v106 admission (was 16KiB) */
typedef struct { SDL_GPUBuffer *buf; uint32_t alloc, total; uint64_t h0, h1, layout, used, last_frame; int nst, gen; uint32_t srcs[16], bytess[16], wclocks[16]; } MappedVtxEntry; /* v105 generation */
static MappedVtxEntry mapped_vtx[MAPPED_VTX_ENTRIES];
static uint64_t mapped_vtx_clock, mapped_vtx_bytes;
static struct { uint64_t h0, h1, layout, fp; uint32_t total; int nst, gen; uint32_t srcs[16], bytess[16], wclocks[16]; } mapped_vtx_seen[MAPPED_VTX_ENTRIES]; /* v106 fp: sampled fingerprint, no first-sighting protect */
static SDL_GPUTransferBuffer *mapped_vtx_xfer;
static uint32_t mapped_vtx_count_kb(uint32_t *kb) {
	uint32_t n = 0; for (int i = 0; i < MAPPED_VTX_ENTRIES; i++) if (mapped_vtx[i].buf) n++;
	*kb = (uint32_t)(mapped_vtx_bytes >> 10); return n;
}
static uint32_t mapped_vtx_budget(void) {
	static uint32_t v; if (!v) { const char *e = getenv("RECOMP_MAPPED_VTX_CACHE_MB");
		int mb = e ? atoi(e) : 6; /* v106 budget 6MiB (was 16) */ if (mb < 1) mb = 1; if (mb > 64) mb = 64; v = (uint32_t)mb << 20; }
	return v;
}
/* streams: nst entries of {guest src addr, bytes, slot}; strides from d.
 * On hit/admit fills offs[slot] with bundle word offsets and returns buf. */
static SDL_GPUBuffer *mapped_vertex_get(int nst, const uint32_t *srcs, const uint32_t *bytess,
		const int *slots, const uint32_t *strides, uint32_t total, uint32_t *offs) {
	if (!mapped_cache_on() || total < MAPPED_VTX_MIN_BYTES || total > (1u << 20) || nst > 16) return 0;
	uint64_t layout = 1469598103934665603ull ^ (uint64_t)nst;
	for (int m = 0; m < nst; m++) {
		layout = (layout ^ srcs[m]) * 1099511628211ull;
		layout = (layout ^ bytess[m]) * 1099511628211ull;
		layout = (layout ^ (uint64_t)slots[m]) * 1099511628211ull;
		layout = (layout ^ strides[m]) * 1099511628211ull;
	}
	uint64_t h0 = 0, h1 = 0;
	if (gwatch_on()) {
		/* v105 stage 3: generation validation, no content hash. A clean
		 * hit costs one page-clock scan per stream; admission still needs
		 * a second sighting with NO write in between, so dynamic bundles
		 * never allocate. Dirty = ring this draw, re-arm the sighting. */
		for (int i = 0; i < MAPPED_VTX_ENTRIES; i++) {
			MappedVtxEntry *e = &mapped_vtx[i];
			if (!e->buf || !e->gen || e->layout != layout || e->total != total || e->nst != nst) continue;
			int clean = 1;
			for (int m = 0; m < nst; m++) { uint32_t since = e->wclocks[m]; if (!gwatch_unchanged(srcs[m], bytess[m], &since)) { clean = 0; break; } e->wclocks[m] = since; }
			if (!clean) { mapped_stats.gen_dirty++;
				/* v106 false-dirty check: shared-page write may not touch bundle bytes */
				uint64_t a0=0,a1=0; for(int m=0;m<nst;m++){uint64_t x,y;mapped_cache_hash(G(srcs[m]),bytess[m],&x,&y);a0^=x+0x9e3779b97f4a7c15ull+(a0<<6)+(a0>>2);a1^=y+0x9e3779b97f4a7c15ull+(a1<<6)+(a1>>2);}
				if ((e->h0||e->h1) && a0==e->h0 && a1==e->h1) { mapped_stats.false_dirty++;
					for(int m=0;m<nst;m++) e->wclocks[m]=mapped_protect(srcs[m],bytess[m]); e->gen=1;
					e->used=++mapped_vtx_clock; e->last_frame=gpu_frame_no; mapped_stats.vtx_hit++; mapped_stats.vtx_clean_bytes+=total;
					uint32_t w=0; for(int m=0;m<nst;m++){offs[slots[m]]=w;w+=(bytess[m]+3)/4+1;} return e->buf; }
				e->gen = 0; break; }
			e->used = ++mapped_vtx_clock; e->last_frame = gpu_frame_no;
			mapped_stats.vtx_hit++; mapped_stats.vtx_clean_bytes += total;
			mapped_stats.gen_hit++; mapped_stats.gen_hash_avoided_bytes += total;
			uint32_t w = 0;
			for (int m = 0; m < nst; m++) { offs[slots[m]] = w; w += (bytess[m] + 3) / 4 + 1; }
			return e->buf;
		}
		mapped_stats.vtx_miss++;
		int seen_i = -1, seen_free = -1;
		for (int i = 0; i < MAPPED_VTX_ENTRIES; i++) {
			if (!mapped_vtx_seen[i].total) { if (seen_free < 0) seen_free = i; continue; }
			if (mapped_vtx_seen[i].gen && mapped_vtx_seen[i].layout == layout && mapped_vtx_seen[i].total == total) seen_i = i;
		}
		{ uint64_t fp = layout; for (int m = 0; m < nst; m++) fp ^= mapped_cache_fingerprint(G(srcs[m]), bytess[m]) + 0x9e3779b97f4a7c15ull + (fp << 6) + (fp >> 2);
		  if (seen_i >= 0) {
			if (mapped_vtx_seen[seen_i].fp != fp) { mapped_vtx_seen[seen_i].fp = fp; return 0; } /* dynamic: re-arm, never protected */
			/* second identical fingerprint: admit below (protect only now) */
		  } else {
			int i = seen_free >= 0 ? seen_free : (int)(mapped_vtx_clock % MAPPED_VTX_ENTRIES);
			memset(&mapped_vtx_seen[i], 0, sizeof mapped_vtx_seen[i]);
			mapped_vtx_seen[i].layout = layout; mapped_vtx_seen[i].total = total; mapped_vtx_seen[i].fp = fp;
			mapped_vtx_seen[i].nst = nst; mapped_vtx_seen[i].gen = 1;
			for (int m = 0; m < nst; m++) { mapped_vtx_seen[i].srcs[m] = srcs[m]; mapped_vtx_seen[i].bytess[m] = bytess[m]; }
			return 0;
		  } }
	} else {
		/* gwatch off: exact v102 hash path */
		uint64_t t0 = us_now();
		for (int m = 0; m < nst; m++) {
			uint64_t a, b; mapped_cache_hash(G(srcs[m]), bytess[m], &a, &b);
			h0 ^= a + 0x9e3779b97f4a7c15ull + (h0 << 6) + (h0 >> 2);
			h1 ^= b + 0x9e3779b97f4a7c15ull + (h1 << 6) + (h1 >> 2);
		}
		mapped_stats.vtx_hash_us += us_now() - t0;
		for (int i = 0; i < MAPPED_VTX_ENTRIES; i++) {
			MappedVtxEntry *e = &mapped_vtx[i];
			if (e->buf && e->h0 == h0 && e->h1 == h1 && e->layout == layout && e->total == total) {
				e->used = ++mapped_vtx_clock; e->last_frame = gpu_frame_no;
				mapped_stats.vtx_hit++; mapped_stats.vtx_clean_bytes += total;
				uint32_t w = 0;
				for (int m = 0; m < nst; m++) { offs[slots[m]] = w; w += (bytess[m] + 3) / 4 + 1; }
				return e->buf;
			}
		}
		mapped_stats.vtx_miss++;
		int seen = 0, seen_free = -1;
		for (int i = 0; i < MAPPED_VTX_ENTRIES; i++) {
			if (!mapped_vtx_seen[i].total) { if (seen_free < 0) seen_free = i; continue; }
			if (!mapped_vtx_seen[i].gen && mapped_vtx_seen[i].h0 == h0 && mapped_vtx_seen[i].h1 == h1 &&
			    mapped_vtx_seen[i].layout == layout && mapped_vtx_seen[i].total == total) seen = 1;
		}
		if (!seen) {
			int i = seen_free >= 0 ? seen_free : (int)(mapped_vtx_clock % MAPPED_VTX_ENTRIES);
			memset(&mapped_vtx_seen[i], 0, sizeof mapped_vtx_seen[i]);
			mapped_vtx_seen[i].h0 = h0; mapped_vtx_seen[i].h1 = h1;
			mapped_vtx_seen[i].layout = layout; mapped_vtx_seen[i].total = total;
			return 0;
		}
	}
	if (gwatch_on() && !h0 && !h1) for (int m = 0; m < nst; m++) { uint64_t x,y; mapped_cache_hash(G(srcs[m]), bytess[m], &x, &y); h0 ^= x + 0x9e3779b97f4a7c15ull + (h0 << 6) + (h0 >> 2); h1 ^= y + 0x9e3779b97f4a7c15ull + (h1 << 6) + (h1 >> 2); } /* v106 stored for false-dirty check */
	uint32_t alloc = 0;
	for (int m = 0; m < nst; m++) alloc += ((bytess[m] + 3) & ~3u) + 4;
	while (mapped_vtx_bytes + alloc > mapped_vtx_budget()) {
		MappedVtxEntry *victim = 0;
		for (int i = 0; i < MAPPED_VTX_ENTRIES; i++) {
			MappedVtxEntry *e = &mapped_vtx[i];
			if (!e->buf || e->last_frame + 8 >= gpu_frame_no) continue;
			if (!victim || e->used < victim->used) victim = e;
		}
		if (!victim) { mapped_stats.cache_fallback++; return 0; }
		SDL_ReleaseGPUBuffer(gpu(), victim->buf);
		mapped_vtx_bytes -= victim->alloc;
		memset(victim, 0, sizeof *victim);
		mapped_stats.cache_evict++;
	}
	MappedVtxEntry *slot = 0;
	for (int i = 0; i < MAPPED_VTX_ENTRIES; i++) if (!mapped_vtx[i].buf) { slot = &mapped_vtx[i]; break; }
	if (!slot) {
		for (int i = 0; i < MAPPED_VTX_ENTRIES; i++) {
			MappedVtxEntry *e = &mapped_vtx[i];
			if (e->last_frame + 8 >= gpu_frame_no) continue;
			if (!slot || e->used < slot->used) slot = e;
		}
		if (!slot) { mapped_stats.cache_fallback++; return 0; }
		SDL_ReleaseGPUBuffer(gpu(), slot->buf);
		mapped_vtx_bytes -= slot->alloc;
		memset(slot, 0, sizeof *slot);
		mapped_stats.cache_evict++;
	}
	SDL_GPUBufferCreateInfo bci = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = alloc };
	SDL_GPUBuffer *buf = SDL_CreateGPUBuffer(gpu(), &bci);
	if (!buf) { mapped_stats.cache_fallback++; return 0; }
	if (!mapped_vtx_xfer) {
		SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (1u << 20) + 4096 };
		mapped_vtx_xfer = SDL_CreateGPUTransferBuffer(gpu(), &xci);
	}
	void *dst = mapped_vtx_xfer ? SDL_MapGPUTransferBuffer(gpu(), mapped_vtx_xfer, true) : 0; /* cycle=true: v100 lesson */
	if (!dst) { SDL_ReleaseGPUBuffer(gpu(), buf); mapped_stats.cache_fallback++; return 0; }
	uint32_t wclocks[16] = {0};
	if (gwatch_on()) for (int m = 0; m < nst; m++) wclocks[m] = mapped_protect(srcs[m], bytess[m]); /* before reading bytes */
	uint32_t w = 0;
	for (int m = 0; m < nst; m++) {
		memcpy((uint8_t *)dst + w * 4, G(srcs[m]), bytess[m]);
		uint32_t pad = ((bytess[m] + 3) & ~3u) + 4 - bytess[m];
		memset((uint8_t *)dst + w * 4 + bytess[m], 0, pad);
		offs[slots[m]] = w;
		w += (bytess[m] + 3) / 4 + 1;
	}
	mapped_stats.memcpy_vertex += total;
	SDL_UnmapGPUTransferBuffer(gpu(), mapped_vtx_xfer);
	uint64_t tu0 = us_now();
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
	if (!cmd) { SDL_ReleaseGPUBuffer(gpu(), buf); mapped_stats.cache_fallback++; return 0; }
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTransferBufferLocation sl = { .transfer_buffer = mapped_vtx_xfer, .offset = 0 };
	SDL_GPUBufferRegion rg = { .buffer = buf, .offset = 0, .size = alloc };
	SDL_UploadToGPUBuffer(cp, &sl, &rg, false);
	SDL_EndGPUCopyPass(cp);
	SDL_SubmitGPUCommandBuffer(cmd);
	mapped_stats.cache_upload_us += us_now() - tu0;
	mapped_stats.upload_vertex += alloc;
	slot->buf = buf; slot->alloc = alloc; slot->total = total;
	slot->h0 = h0; slot->h1 = h1; slot->layout = layout; slot->nst = nst; slot->gen = gwatch_on();
	for (int m = 0; m < nst; m++) { slot->srcs[m] = srcs[m]; slot->bytess[m] = bytess[m]; slot->wclocks[m] = wclocks[m]; }
	slot->used = ++mapped_vtx_clock; slot->last_frame = gpu_frame_no;
	mapped_vtx_bytes += alloc;
	return buf;
}
/* GXM's SceGxmTextureAddrMode: 0 repeat, 1 mirror, 2 clamp match SDL's REPEAT/MIRROR/CLAMP 1:1; the
 * rest (3 mirror-once, 4 repeat-ignore-border, 5-7 clamp-full/half-border) have no direct SDL
 * equivalent, so fold to the nearest: 3,5,6,7 -> clamp, 4 -> repeat. */
static SDL_GPUSamplerAddressMode gxm_addr_mode(int m) {
	switch (m & 15) {
	case 0: return SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
	case 1: return SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT;
	case 2: return SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
	case 4: return SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
	default: return SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;   /* 3, 5, 6, 7 */
	}
}
/* anisotropic filtering (settings "anisotropy" 1 off / 2 / 4 / 8 / 16, default 16, Android 1; RECOMP_ANISO wins): the
 * Vita samples with little or none, so surfaces at a glancing angle -- floors, walls, roads -- blur into
 * their small mip levels. (Measured 2026-10-10 on two Uncharted replays: no pixel changed, nor with every
 * sampler clamped to mip 0 -- its textures are so low-resolution that nothing on screen minifies at
 * 960x544 and up; it is here for games and scenes that do.)
 * Every linearly minified texture gets it; point-sampled ones (UI, lookup tables) stay exact. A change
 * of setting rebuilds the samplers between scenes (gfx_gpu_begin_scene). gfxreplay: off unless asked,
 * so replays compare against the software path exactly. */
static int aniso_cur = -1;
static int aniso_want(void) {
	extern int settings_int(const char *, int); extern unsigned settings_gen(void);
	if (cpu_lean2()) { static int cached = -1; static unsigned gen; static const char *env_seen;
		unsigned g = settings_gen(); if (cached > 0 && g == gen) return cached;
		if (!env_seen) env_seen = getenv("RECOMP_ANISO");
		int n = env_seen ? atoi(env_seen) : settings_int("anisotropy", DEFAULT_ANISOTROPY);
		cached = n >= 16 ? 16 : n >= 8 ? 8 : n >= 4 ? 4 : n >= 2 ? 2 : 1; gen = g; return cached; }
	const char *e = getenv("RECOMP_ANISO"); int n = e ? atoi(e) : settings_int("anisotropy", DEFAULT_ANISOTROPY);
	return n >= 16 ? 16 : n >= 8 ? 8 : n >= 4 ? 4 : n >= 2 ? 2 : 1;
}
static SDL_GPUSampler *tex_sampler(TexEntry *e, int minf, int magf, int addru, int addrv, int miplin, int levels) {
	int trilinear = (minf & 3) == 2 || miplin;   /* SCE_GXM_TEXTURE_FILTER_MIPMAP_LINEAR or the mip filter (gfx.h GFX_TEX_MIP_LINEAR): blend the two nearest levels */
	int mi = minf ? (trilinear ? 2 : 1) : trilinear ? 3 : 0;   /* the cache key keeps the mip mode too (it didn't: a texture sampled first with nearest mips kept that sampler for its trilinear draws) */
	minf = minf ? 1 : 0; magf = magf ? 1 : 0;
	SDL_GPUSamplerAddressMode mu = gxm_addr_mode(addru), mv = gxm_addr_mode(addrv);
	int iu = (int)mu, iv = (int)mv;
	if (e->samp[mi][magf][iu][iv]) return e->samp[mi][magf][iu][iv];
	SDL_GPUSamplerCreateInfo ci = {0};
	ci.min_filter = minf ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
	ci.mag_filter = magf ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
	ci.mipmap_mode = trilinear ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
	ci.address_mode_u = mu; ci.address_mode_v = mv; ci.address_mode_w = mu;
	ci.max_lod = 1000.0f;   /* Senran v31: v29 max_lod=0 reverted (bound_levels=1 made mip views sample level 0; crash bisect back to v28 behaviour) */
	if (minf && aniso_cur > 1 && levels > 1) {   /* Senran v27: a 1-level texture (2D title/effect layers) cannot minify through mips, so aniso+forced trilinear there is a visual no-op that may still pay the aniso path on Mali; Maksimal aniso16 stays on every texture that really has mips. With trilinear mips: Apple GPUs filter anisotropically only between levels, and blending levels removes the mip bands the Vita's nearest-mip sampling shows on floors */
		ci.enable_anisotropy = true; ci.max_anisotropy = (float)aniso_cur; ci.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
	}
	return e->samp[mi][magf][iu][iv] = SDL_CreateGPUSampler(gpu(), &ci);
}
static void views_release_samplers(void);   /* below, with the views */
static void tex_release_samplers(TexEntry *e) {
	for (int a = 0; a < 4; a++) for (int b = 0; b < 2; b++) for (int c = 0; c < 3; c++) for (int d = 0; d < 3; d++) if (e->samp[a][b][c][d]) { SDL_ReleaseGPUSampler(gpu(), e->samp[a][b][c][d]); e->samp[a][b][c][d] = 0; }
}
/* (address, format, width, height) cache: re-decodes/re-uploads when the guest overwrites a
 * texture's bytes in place (see get_texture's change detection) or its layout changes */
/* RECOMP_GPU_PASS_COUNT=1 (pass_count.h, ANDROID-PERF-04): the breaks of an open scene's render pass, printed every 60 presents */
static PassCount pass_count;
static uint64_t n_pipe_switch, n_pipe_draws;   /* Senran v10: pipeline binds that switch (vs repeat) in scene passes, reported with the pass-count line: sorting opaque draws by pipeline only pays if switches are a large share */
static int pass_count_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_GPU_PASS_COUNT"); v = (e && *e && *e != '0') || rame_census_on(); } return v; }
static void pass_count_upload(void);   /* (below, with the batch) */
/* a texture decoded from memory a GPU target has since been downloaded over: decode it again */
static void textures_invalidate(uint32_t lo, uint32_t hi) {
	for (int i = 0; i < ntextures; i++) if (textures[i].addr >= lo && textures[i].addr < hi) { textures[i].stale = 1; textures[i].full = 1; textures[i].checked_frame = 0; }
}
/* a sampler unit the fragment program reads but the draw left unbound: sample transparent black
 * (SDL_GPU still requires every declared sampler to be bound to something) instead of the scene's
 * own colour target -- binding the render target currently being drawn into as one of its own
 * inputs is a read-after-write hazard within the same render pass, undefined on real hardware and
 * every modern API alike, not just "the wrong pixels". */
static SDL_GPUTexture *dummy_texture(void) {
	static SDL_GPUTexture *tex; static int tried;
	if (tried) return tex;
	tried = 1;
	SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
		.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = 1, .height = 1, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
	tex = SDL_CreateGPUTexture(gpu(), &tci);
	if (!tex) return 0;
	uint8_t px[4] = {0, 0, 0, 0};
	SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 4 };
	SDL_GPUTransferBuffer *xb = SDL_CreateGPUTransferBuffer(gpu(), &xci);
	void *map = SDL_MapGPUTransferBuffer(gpu(), xb, true); memcpy(map, px, 4); SDL_UnmapGPUTransferBuffer(gpu(), xb);
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu()); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTextureTransferInfo src = { .transfer_buffer = xb, .pixels_per_row = 1, .rows_per_layer = 1 };
	SDL_GPUTextureRegion dst = { .texture = tex, .w = 1, .h = 1, .d = 1 };
	SDL_UploadToGPUTexture(cp, &src, &dst, true);
	SDL_EndGPUCopyPass(cp); SDL_SubmitGPUCommandBuffer(cmd);
	SDL_ReleaseGPUTransferBuffer(gpu(), xb);
	return tex;
}
/* Senran v112 Shadow Off: a 1x1 white texture bound on the shadow-map
 * unit. The game's compare is manual (sampled occluder depth vs receiver
 * depth); far depth (1.0) reads as fully lit, so shadows disappear even
 * before the caster scene is learned/skipped. */
static SDL_GPUTexture *white_texture(void) {
	static SDL_GPUTexture *tex; static int tried;
	if (tried) return tex;
	tried = 1;
	SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
		.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = 1, .height = 1, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
	tex = SDL_CreateGPUTexture(gpu(), &tci);
	if (!tex) return 0;
	uint8_t px[4] = {255, 255, 255, 255};
	SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 4 };
	SDL_GPUTransferBuffer *xb = SDL_CreateGPUTransferBuffer(gpu(), &xci);
	void *map = SDL_MapGPUTransferBuffer(gpu(), xb, true); memcpy(map, px, 4); SDL_UnmapGPUTransferBuffer(gpu(), xb);
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu()); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTextureTransferInfo src = { .transfer_buffer = xb, .pixels_per_row = 1, .rows_per_layer = 1 };
	SDL_GPUTextureRegion dst = { .texture = tex, .w = 1, .h = 1, .d = 1 };
	SDL_UploadToGPUTexture(cp, &src, &dst, true);
	SDL_EndGPUCopyPass(cp); SDL_SubmitGPUCommandBuffer(cmd);
	SDL_ReleaseGPUTransferBuffer(gpu(), xb);
	return tex;
}
/* (re)create e->tex for this texture and upload its contents: a 2D texture with every mip level
 * it carries (gfx_soft.c's chain addressing), so the sampler can minify like the hardware
 * instead of aliasing level 0; a cube map (layout 3) as a 6-layer 2D array, one level, its faces
 * in GXM's +X -X +Y -Y +Z -Z order (the shader selects the face: usse_spirv.c's emit_smp) */
/* ---- Senran v13: the aux pass (shaders/yuv.frag, MSL twin aux_msl below with the view shaders) and
 * the two features built on it, plus the overdraw counter. One fragment shader, two modes:
 * 0 = YUV420P2/P3 -> RGBA8 (upload_texture_yuv: a movie frame's CPU decode was 4.9 ms of the title
 * screen), 1 = the mixed-resolution delta composite (the flush's mix groups: big blended 2D draws
 * of the presented scene drawn into a 1x layer seeded from the scene, only their delta composited
 * back at render scale -- at 2x those quads' overdraw is the drop, GPU busy 32.3 ms).
 * RECOMP_MIXED_2D=0|1 forces the mixed layer off/on; unset, settings "render_scale_mode" == 1
 * ("2x Pintar") turns it on. Default off either way. RECOMP_GPU_NO_YUV=1: YUV decodes on the CPU
 * as before. RECOMP_OVERDRAW_LOG=1: the counter below without the mixed layer. */
typedef struct { uint32_t p[4]; float q[4]; } AuxU;   /* p: mode, full range, U first, planar; q.xy: 1/scene texels (delta) */
static int aux_pass(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *dst, uint32_t dw, uint32_t dh, SDL_GPUTexture *s0, SDL_GPUTexture *s1, SDL_GPUTexture *s2,
                    const AuxU *u, const SDL_Rect *scissor, SDL_GPULoadOp load_op, int add_blend, SDL_GPUTextureFormat fmt);
static int mixed_on(void) {   /* re-read once a presented frame: the menu's pick applies next frame */
	/* Senran v36: precedence per settings.h -- a saved in-game render_scale_mode wins;
	 * RECOMP_MIXED_2D (always set by NativActivity from the Setup Render choice) is only
	 * the default before any in-game value is saved, so the Setup choice applies on first
	 * launch and the in-game Penuh/Pintar toggle works after that. Headless/scripted:
	 * the env wins (deterministic tests). Before v36 the env always won, so the in-game
	 * toggle did nothing and Pintar was identical to Penuh whenever Setup said Penuh. */
	static int v = -1; static uint64_t frame = ~0ull;
	if (frame != gpu_frame_no) {
		frame = gpu_frame_no;
		const char *e = getenv("RECOMP_MIXED_2D"), *h = getenv("RECOMP_HEADLESS");
		const int headless = h && *h && *h != '0';
		const int saved = settings_has("render_scale_mode");
		int nv; const char *src;
		if (saved && !headless) { nv = settings_int("render_scale_mode", 0) == 1; src = "in-game setting"; }
		else if (e && *e) { nv = atoi(e) != 0; src = headless ? "env (headless)" : "env (Setup default, no in-game value saved)"; }
		else { nv = 0; src = "default"; }
		if (nv != v) fprintf(stderr, "    gpu: render_scale_mode effective %s (source: %s; RECOMP_MIXED_2D=%s, saved render_scale_mode=%s)\n",
		                     nv ? "Smart (mixed effects)" : "Full (full scale)", src, e && *e ? e : "(unset)",
		                     saved ? (settings_int("render_scale_mode", 0) == 1 ? "1" : "0") : "(none)");
		v = nv;
	}
	return v;
}
/* Senran v81 effect_scale + v112 Effects/Shadow modes (effects_shadow.h).
 * effects_mode 0 Penuh/Full, 1 Dikurangi/Reduced, 2 Mati/Off;
 * shadow_mode 0 Asli/Native, 1 Setengah/Half, 2 Mati/Off. Env
 * RECOMP_EFFECTS_MODE / RECOMP_SHADOW_MODE wins (preset Maksimal/Vita3K-like
 * force 0/0 in NativActivity without overwriting saved choices); saved
 * settings otherwise; fresh defaults Full/Native. The v81 effect_scale
 * setting is superseded: NativActivity migrates a saved effect_scale < 1
 * to Reduced once, and the layer scale now follows effects_mode (Reduced
 * 0.5x = the proven Lowest layer; Full/Off 1x so UI/2D stays sharp). */
static int fx_mode_cached(const char *key, const char *env_name, const char *label) {
	extern int settings_int(const char *, int); extern unsigned settings_gen(void);
	static struct { const char *key; int value; unsigned gen; int logged; } cache[2];
	int slot = key[0] == 'e' ? 0 : 1;
	unsigned g = settings_gen();
	if (cache[slot].key && cache[slot].gen == g) return cache[slot].value;
	const char *e = getenv(env_name);
	int v = fx_mode_clamp(e && *e ? atoi(e) : settings_int(key, 0));
	if (!cache[slot].logged || cache[slot].value != v)
		fprintf(stderr, "    gpu: %s mode %d (%s, source %s)\n", label, v,
		        slot == 0 ? (v == 0 ? "Penuh/Full" : v == 1 ? "Dikurangi/Reduced" : "Mati/Off")
		                  : (v == 0 ? "Asli/Native" : v == 1 ? "Setengah/Half" : "Mati/Off"),
		        e && *e ? env_name : key);
	cache[slot].key = key; cache[slot].value = v; cache[slot].gen = g; cache[slot].logged = 1;
	return v;
}
static int effects_mode(void) { return fx_mode_cached("effects_mode", "RECOMP_EFFECTS_MODE", "effects"); }
static int shadow_mode(void) { return fx_mode_cached("shadow_mode", "RECOMP_SHADOW_MODE", "shadow"); }
/* Senran vc217 candidate: Resolusi mob slider (mob_res_pct 10..100,
 * step 5 in both UIs, default 100 = full/original; Lowest writes 50
 * once). The old method skipped the EN00/zako outline hull
 * (mob_low_pct share); Nelliel replaced it: ordinary mobs now render
 * at mob_res_pct% of the scene texels, outline kept, main
 * character/bosses/playable untouched at full scene scale. Back-
 * compat: while mob_res_pct has never been saved, the legacy mob_low
 * boolean decides (1 -> 50%, 0/absent -> 100%); the UIs keep mob_low
 * in sync (pct < 100) so a downgrade still renders mobs at 0.5x.
 * Classification is the proven mob_low.h identity: both EN00 body
 * variants register their geometry, and an outline draw (program
 * shared with main/boss) is a mob outline only when its geometry
 * matches an EN00 body this/previous frame (per-submesh keys, plus
 * merged-outline index-range overlap + shared vertex stream;
 * kill-switch RECOMP_MOB_LOW_MERGED=0). Tagged draws are deferred
 * inside their opaque segment and rendered into the mob layer at the
 * recorded pct (half_layer.h, mob_half_group at the flush); anything
 * doubtful falls back to the original draw order for that segment.
 * The mob_low_pct value is kept in settings but no longer used.
 * Census logs every 60 presented frames while pct < 100 or effects
 * are Reduced (half census at the flush), so a log proves engage or
 * names the fallback. Env: RECOMP_MOB_RES_PCT wins (Maksimal/Vita3K-
 * like force 100 in NativActivity, saved choice kept), then legacy
 * RECOMP_MOB_LOW (1 -> 50, 0 -> 100). Live: read per draw, cached
 * against settings_gen; a mid-batch change only tags new draws, the
 * flush renders each segment at its recorded pct or falls back. */
static int mob_res_pct(void) { extern int settings_int(const char *, int); extern int settings_has(const char *); extern unsigned settings_gen(void);
	static int v = -1; static unsigned gen;
	unsigned g = settings_gen(); if (v >= 0 && gen == g) return v;
	const char *e = getenv("RECOMP_MOB_RES_PCT");
	const char *le = getenv("RECOMP_MOB_LOW");
	int nv; const char *src;
	if (e && *e) { nv = mob_res_pct_clamp(atoi(e)); src = "RECOMP_MOB_RES_PCT"; }
	else if (le && *le) { nv = mob_res_pct_legacy(atoi(le) != 0); src = "RECOMP_MOB_LOW"; }
	else if (settings_has("mob_res_pct")) { nv = mob_res_pct_clamp(settings_int("mob_res_pct", 100)); src = "mob_res_pct setting"; }
	else { nv = mob_res_pct_legacy(settings_int("mob_low", 0) != 0); src = "mob_low legacy setting"; }
	if (nv != v) fprintf(stderr, "    gpu: mob_res_pct %d%% (source %s; render mob EN00 at %d%% of scene texels, outline kept, main/boss/playable full%s)\n", nv, src, nv, nv >= 100 ? "; 100% = full/off, no mob layer" : "");
	v = nv; gen = g; return v; }
static int mob_res_on(void) { return mob_res_pct() < 100; }
static MobLowTable mob_table;
static uint64_t mob_body_draws, mob_outline_seen, mob_matched;
/* mismatch-reason census (mob_low.h): why outlines missed, plus
 * live-collision evictions while noting bodies. Census only; the tag
 * criteria are unchanged, so main/boss outline is never tagged. */
static uint64_t mob_miss_stale, mob_miss_idxstream, mob_miss_idx, mob_miss_stream, mob_miss_none, mob_coll, mob_merged;
/* kill-switch for the merged-outline overlap criterion only
 * (RECOMP_MOB_LOW_MERGED=0: geometry keys + census stay, merged
 * outlines render in the scene pass; mob_res_pct 100 = full rollback) */
static int mob_merged_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_MOB_LOW_MERGED"); v = !(e && *e && *e == '0'); } return v; }
/* Diagnostik-gated geometry samples (record_stats_on / diag_hitch, or
 * RECOMP_MOB_LOW_SAMPLE=1): a few body + outline draws per census
 * window with indices/count/stream0. */
static int mob_sample_left[3] = { 6, 6, 2 };   /* body, outline-miss, outline-match */
static int mob_sample_on(void) { static int e = -1; if (e < 0) { const char *v = getenv("RECOMP_MOB_LOW_SAMPLE"); e = v && *v && *v != '0'; } return e || record_stats_on(); }
static void mob_sample(int kind, const char *what, const GfxDraw *d, uint32_t vh, uint32_t fh, int reason, uint64_t stale_age) {
	if (!mob_sample_on() || mob_sample_left[kind] <= 0) return;
	mob_sample_left[kind]--;
	fprintf(stderr, "    gpu: mob_low sample %s fr %llu idx %08x count %u stream0 %08x nstream %d stride0 %u prim %08x idxfmt %u dw %d df %u blend %d/%d cull %d vh %08x fh %08x reason %d stale-age %llu\n",
	        what, (unsigned long long)gpu_frame_no, d->indices, d->count,
	        d->nstream > 0 ? d->stream[0] : 0, d->nstream, d->nstream > 0 ? d->stride[0] : 0,
	        d->prim, d->index_format, d->depth_write, d->depth_func,
	        d->blend.present ? d->blend.color_func : -1, d->blend.present ? d->blend.alpha_func : -1,
	        d->cull, vh, fh, reason,
	        (unsigned long long)stale_age); }
/* vc217 half-layer proof counters (mob + particle), reported by the
 * half census at the flush: groups/draws actually rendered reduced,
 * fallback segments by reason, blocker bits seen. A zero group count
 * with a named fallback is a visible no-op, never a silent one. */
static struct {
	uint64_t mob_groups, mob_draws, fx_groups, fx_draws, fx_thinned;   /* fx_thinned: kept for log/CSV shape, must stay 0 since the parity thinning was removed (kedip 2026-12-23) */
	uint64_t fx_blocked_untagged;   /* vc231: blocked fx draws rendered in place, never thinned/poisoning */
	uint64_t fx_whole_fallback, fx_whole_by_reason[HALF_R_N];   /* kedip: fx draws issued whole at scene scale because their segment/batch could not use the 0.5x layer, by HALF_R_* reason (off = Render 3D/kill-switch/mode switch) */
	uint64_t mob_fallback[HALF_R_N], fx_fallback[HALF_R_N];
	uint64_t mob_block_bits, fx_block_bits;   /* OR over the census window, reset at print */
	int last_mob_count, last_fx_count, last_reason;
	int max_mob_count, max_fx_count;   /* largest segment this window vs the floor */
} half_stats;
static const char *const half_reason_name[HALF_R_N] =
	{ "ok", "off", "scene", "light", "block", "dir", "clear", "cap" };
/* Kedip diagnostic (2026-12-23): aggregate counters only, reported
 * with the other suspects in one line per 60 presents at
 * gfx_gpu_present (present dropped/repeat, shadow skip, post
 * FXAA/CAS, fb-blend, fx whole-fallback). No per-draw log: the
 * transformation lettering has no known identity to mark, and a
 * per-draw line in the skill burst would spam and perturb pacing.
 * ui_always_*: presented depth-ALWAYS blended draws (UI/cutin/
 * lettering candidates) by blend bucket (effects_shadow.h);
 * fb_asq: presented FRAGCOLOR draws accepted to the alpha-squared
 * blend classes (ADD_ASQ/LERP_ASQ); shadow_*_frames: distinct
 * presented frames whose learned caster scene was skipped / ran
 * under Shadow Half/Off (Half should read ~30/30 per 60). */
static struct {
	uint64_t ui_always[KEDIP_UI_N];
	uint64_t fb_asq;
	uint64_t shadow_skip_frames, shadow_run_frames;
	uint64_t shadow_skip_last, shadow_run_last;   /* gpu_frame_no dedup, ~0 = none yet */
} kedip_stats = { {0}, 0, 0, 0, ~0ull, ~0ull };
/* 1 = EN00 body, 2 = geometry-matched EN00 outline, 0 = not a mob
 * draw. Called in gfx_gpu_draw once vp/fp are known; the tag rides
 * the BatchDraw to the flush. Nothing is skipped here any more. */
static int mob_low_classify(const GfxDraw *d, const UsseProgram *vp, const UsseProgram *fp) {
	if (!mob_res_on()) return 0;
	uint32_t vh = usse_program_hash(vp), fh = usse_program_hash(fp);
	int en00_body = mob_low_is_en00_body(vh, fh);
	int outline = mob_low_is_outline(vh, fh);
	if (!en00_body && !outline) return 0;
	/* vc218: player clothes sometimes entered the mob layer. EN00
	 * body+outline vertex stride is 56; playable/main/boss clothes
	 * and outline are stride 48. Gate on stride before registering
	 * or matching, so player clothes can never be tagged even on a
	 * geometry/allocation collision. */
	if (!mob_low_stride_ok(d->nstream > 0 ? d->stride[0] : 0)) return 0;
	/* UI gate: depth-ALWAYS is 2D/UI (panel/portrait/pause), never
	 * an EN00 mob; return before registering body geometry so a
	 * UI draw cannot seed an outline match either. */
	if (half_ui_excluded(0, d->depth_func)) return 0;
	if (en00_body) {
		mob_body_draws++;
		mob_coll += (uint64_t)mob_low_note_body_streams(&mob_table, d->indices, d->count, d->stream, d->nstream, d->index_format ? 4 : 2, gpu_frame_no);
		mob_sample(0, "body", d, vh, fh, -1, 0);
		return 1;
	}
	mob_outline_seen++;
	int reason = MOB_LOW_R_NONE; uint64_t stale_age = 0;
	int m = mob_low_match_streams(&mob_table, d->indices, d->count, d->stream, d->nstream, d->index_format ? 4 : 2, gpu_frame_no, mob_merged_on(), &reason, &stale_age);
	if (m > 0) { mob_matched++; if (m == 4) mob_merged++; mob_sample(2, "outline-match", d, vh, fh, reason, stale_age); return 2; }
	if (reason == MOB_LOW_R_STALE) mob_miss_stale++;
	else if (reason == MOB_LOW_R_IDX_STREAM) mob_miss_idxstream++;
	else if (reason == MOB_LOW_R_IDX) mob_miss_idx++;
	else if (reason == MOB_LOW_R_STREAM) mob_miss_stream++;
	else mob_miss_none++;
	mob_sample(1, "outline-miss", d, vh, fh, reason, stale_age);
	return 0; }
/* Senran v116 sub-1x 3D layer (sub3d.h): sub3d_scale 0 off (1x) /
 * 1 = 0.75x / 2 = 0.5x, 3D draws only, UI/HUD/text stays 1x.
 * RECOMP_SUB3D_SCALE wins (Maksimal/Vita3K-like force 0 in
 * NativActivity without overwriting the saved choice); saved setting
 * otherwise; fresh default off (Lowest writes 0.75x once). Live: read
 * at each flush, a change applies from the next presented scene. */
static int sub3d_mode(void) {
	extern int settings_int(const char *, int); extern unsigned settings_gen(void);
	static int value = -1; static unsigned gen;
	unsigned g = settings_gen();
	if (value >= 0 && gen == g) return value;
	const char *e = getenv("RECOMP_SUB3D_SCALE");
	int v = sub3d_clamp(e && *e ? atoi(e) : settings_int("sub3d_scale", 0));
	if (value != v)
		fprintf(stderr, "    gpu: sub3d mode %d (%s, source %s)\n", v,
		        v == 1 ? "3D 0.75x, UI 1x" : v == 2 ? "3D 0.5x, UI 1x" : "off (1x)",
		        e && *e ? "RECOMP_SUB3D_SCALE" : "sub3d_scale");
	value = v; gen = g;
	return v;
}
/* v117 proof counters: seen/ok/candidate/blocker breakdown + the last
 * presented batch's shape, so a log proves activation (groups>0) or
 * names the exact gate that still blocks, with dims. */
static struct { uint64_t groups, draws, ui_draws, fallback[SUB3D_R_N];
	uint64_t seen, ok, cand3d, blk[SUB3D_B_N];
	uint32_t last_vw, last_vh, last_gw, last_gh; int last_gsx, last_gsy;
	int last_draws, last_3d, last_runs, last_blk, last_reason, last_movie;
} sub3d_stats;
static const char *const sub3d_reason_name[SUB3D_R_N] =
	{ "ok", "off", "scene", "movie", "scale", "depth", "split", "light", "runs", "block", "widen" };
static FxShadowStats fx_stats;
void gfx_gpu_fx_stats(FxShadowStats *out) {
	*out = fx_stats;
	out->effects_mode = (uint32_t)effects_mode();
	out->shadow_mode = (uint32_t)shadow_mode();
}
/* learned shadow-caster surfaces (from receiver binds) + per-frame seq */
static ShadowSurface shadow_learned[4]; static int shadow_nlearned;
static uint32_t fx_seq; static uint64_t fx_seq_frame = ~0ull;
static uint64_t fx_rej[FX_REJ_N];   /* v114 diagnostic: why blended draws are not effects */
static void shadow_learn(uint32_t addr, uint32_t w, uint32_t h) {
	if (!addr || !w || !h) return;
	for (int i = 0; i < shadow_nlearned; i++)
		if (shadow_learned[i].addr == addr && shadow_learned[i].w == w && shadow_learned[i].h == h) return;
	if (shadow_nlearned < 4) {
		shadow_learned[shadow_nlearned] = (ShadowSurface){ addr, w, h };
		shadow_nlearned++;
		fprintf(stderr, "    gpu: shadow surface learned %#x %ux%u (caster scene skip armed for Half/Off)\n", addr, w, h);
	}
}
static float effect_scale(void) { return fx_layer_scale(effects_mode()); }
static int effect_layer_on(void) { return mixed_on() || effect_scale() < 0.999f; }
static uint32_t last_mix_w, last_mix_h; static float last_mix_effect = 1.0f;   /* v81 log: actual layer size */
static int overdraw_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_OVERDRAW_LOG"); v = e && *e && *e != '0'; } return v; }
static int alpha_scissor_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_ALPHA_SCISSOR"); v = e && *e && *e != '0'; } return v; }   /* Senran v17 choice 1 */
/* the counter, accumulated between the present log's once-a-second lines (gfx_gpu_present): areas in
 * fullscreen-equivalents (NDC area / 4, clipped to the screen), so 2.5 means two and a half screens
 * of blended fragments a frame. cand: draws the mixed layer took (or would take, counter-only);
 * blended: every blended/FRAGCOLOR-blend draw of a presented scene at render scale > 1 with a
 * viewport, candidate or not. groups/composites: mix groups actually executed at a flush. */
static struct { uint32_t cand_draws, blended_draws, groups, composites, yuv_uploads; double cand_area, blended_area, composite_area;
	/* Senran v14: why blended draws were NOT candidates (1 line/s with the overdraw line, Pintar only
	 * in practice): v13's candidate/groups/composites were 0.00 in every device log -- the 2D draws
	 * are HUD-classified in Hor+ and were rejected outright, and most HUD draws are ~0.03 screen
	 * with >6 indices, under the old 0.25 area rule. rej_group: a candidate group the flush drew
	 * at scale because seed+composite would cost more than the 1x saving. */
	uint32_t rej_depth, rej_area, rej_blend, rej_blend_func, rej_blend_src, rej_blend_dst, rej_fetch, rej_w, rej_other, rej_group, cand_hud, moved_draws, bounds_skipped_1x; uint64_t hud_scissor; double hud_scissor_saved, max_sum_box; } od_stats; /* v156 moved/bounds-skip/max-ratio counters */   /* v93 */
/* v53 bisect: v49 sampled all-draw overdraw (RECOMP_OVERDRAW_SAMPLE) removed. v55: the
 * v49 per-draw state cache is removed too (see issue_draws) -- no v49 gfx change remains. */
/* texture formats whose texels don't survive an 8-bit UNORM upload: signed, 16/32-bit integer,
 * float and depth families (SceGxmTextureBaseFormat S8 .. F32F32, the 16-bit x4 families) -- a
 * deferred renderer's G-buffers (world positions, normals, depth) are these. They upload as
 * RGBA32_FLOAT instead, exactly as the software sampler decodes them. Also the high-numbered
 * ones of the same kind: SBC4 / SBC5 (0x89 / 0x8b), S8S8S8 (0x99) and U2F10F10F10 (0x9a) --
 * Killzone: Mercenary's normalisation cube map is S8S8S8, and as UNORM every direction it
 * returned lost its sign: its lit floors and walls came out a sixth as bright as on the
 * interpreter, the reflections tinted blue */
static int tex_wide(uint32_t format) {
	uint32_t b = format >> 24;
	return b == 0x01 || b == 0x06 || (b >= 0x08 && b <= 0x1f && b != 0x0c) || b == 0x89 || b == 0x8b || b == 0x99 || b == 0x9a;
}
/* UBC1/2/3 (DXT1/3/5) go to the GPU as BC1/2/3 textures, their blocks copied straight from guest
 * memory (gfx_texture_blocks: the software decoder's own block addressing), instead of being
 * decoded here a texel() call per pixel -- that decode was the hottest host function of Unit 13's
 * boot and 725 ms of the first frame of its level (frame_757: ~210 BC textures, mostly 256-512
 * square, swizzled, with mips). Only swizzle 0 (ABGR, the natural order): an SDL GPU texture has
 * no component swizzle, so the others decode as before. UBC4 likewise goes up as BC4 only as
 * SWIZZLE1_R, which is exactly how a BC4_R texture samples, (r, 0, 0, 1); Killzone: Mercenary's
 * UBC4 UI textures are R111 (white, the channel as alpha) and take the decode path.
 * NOT bit-exact with the decode path, by the hardware's arithmetic: Apple's BC decoder (measured
 * on random blocks, every texel matched) expands the endpoints by bit replication as the
 * software does, but interpolates in 6-bit fixed point -- colour (43*e0 + 21*e1 + 32) >> 6, the
 * 3-colour average (e0 + e1 + 1) >> 1, BC3 alpha with weights like 55/64, 46/64 -- where
 * gfx_soft.c's dxt_rgb divides in float and rounds; a texel differs by up to 2/255 (about a third
 * of interpolated texels by 1, ~1.5% by 2). Downstream that is a 1-unit flip of a packed G-buffer
 * byte or of a 10-bit HDR float (4/255 in the 8-bit view) and, on Unit 13's menu, up to 4/255 on
 * 0.05% of the frame. RECOMP_GPU_NO_BC=1 is the exact path. Other GPUs' decoders differ again.
 * Returns the SDL format, or INVALID when this texture takes the decode path. */
static SDL_GPUTextureFormat tex_bc_format(const GfxTexture *t, int cube) {
	static int off = -1; if (off < 0) off = getenv("RECOMP_GPU_NO_BC") != 0;   /* RECOMP_GPU_NO_BC=1: decode every BC texture on the CPU, as before (an A/B check) */
	static int supported[4][2];   /* [format][cube]: 0 unknown, 1 yes, 2 no -- SDL_GPUTextureSupportsFormat once each */
	uint32_t base = t->format >> 24;
	if (off || base < 0x85 || base > 0x88 || ((t->format >> 12) & 7)) return SDL_GPU_TEXTUREFORMAT_INVALID;
	static const SDL_GPUTextureFormat f[4] = { SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM, SDL_GPU_TEXTUREFORMAT_BC4_R_UNORM };
	int k = (int)base - 0x85;
	if (!supported[k][cube]) {
		supported[k][cube] = SDL_GPUTextureSupportsFormat(gpu(), f[k], cube ? SDL_GPU_TEXTURETYPE_2D_ARRAY : SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER) ? 1 : 2;
		if (supported[k][cube] == 2) fprintf(stderr, "    gpu: BC%d textures%s not supported by this device: decoded on the CPU\n", k + 1, cube ? " (array)" : "");
	}
	return supported[k][cube] == 1 ? f[k] : SDL_GPU_TEXTUREFORMAT_INVALID;
}
static uint32_t n_tex_uploads, n_tex_bc;   /* this frame's texture uploads, and how many of them went up as BC blocks */
/* the native BC upload: every level (or cube face) into ONE transfer buffer at its own offset,
 * mapped once (block-aligned offsets, as Metal's buffer-to-texture copy requires of compressed
 * formats). The region is the level's size in texels (max(1, w>>l)): a level smaller than a block
 * (the 2x2 and 1x1 mips) still carries a whole block, and Metal takes a region that reaches the
 * texture's edge without rounding it to the block size; pixels_per_row/rows_per_layer (Vulkan's
 * bufferRowLength/ImageHeight, in texels and a multiple of the block size) are the padded block
 * grid -- Metal derives the row pitch from the region's width itself. */
static uint8_t *tring_begin(uint32_t bytes, uint32_t *off); static void tring_end(SDL_GPUCommandBuffer *cmd, uint32_t lo, uint32_t hi); static SDL_GPUTransferBuffer *tring_map_buffer(void);   /* (the staging ring, below) */
static int upload_texture_bc(TexEntry *e, const GfxTexture *t, int cube, int levels, int layers) {
	size_t total = 0; uint32_t bsz = (t->format >> 24) == 0x85 || (t->format >> 24) == 0x88 ? 8 : 16;   /* UBC1/UBC4: 8-byte blocks */
	GfxTexture lv[16 * 6]; int n = 0;
	size_t off[16 * 6];
	for (int l = 0; l < levels && n < 16 * 6; l++) for (int f = 0; f < layers && n < 16 * 6; f++, n++) {
		if (cube) gfx_texture_face_level(t, f, l, &lv[n]); else gfx_texture_level(t, l, &lv[n]);
		off[n] = total; total += ((size_t)bsz * ((lv[n].width + 3u) / 4) * ((lv[n].height + 3u) / 4) + 15) & ~(size_t)15;
	}
	/* through the staging ring as the decoded uploads go (a transfer buffer created and released per upload was Killzone's
	 * streamed BC textures' 0.8 ms a frame on Vulkan, 2026-10-25); one too big for it takes a buffer of its own */
	uint32_t base = 0; uint8_t *map = total <= UINT32_MAX ? tring_begin((uint32_t)total, &base) : 0;
	SDL_GPUTransferBuffer *xb = 0, *src_buf;
	if (map) src_buf = tring_map_buffer();
	else {
		SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (Uint32)total };
		if (!(xb = SDL_CreateGPUTransferBuffer(gpu(), &xci))) return 0;
		if (!(map = SDL_MapGPUTransferBuffer(gpu(), xb, false))) { SDL_ReleaseGPUTransferBuffer(gpu(), xb); return 0; }
		src_buf = xb;
	}
	for (int i = 0; i < n; i++) gfx_texture_blocks(&lv[i], map + base + off[i]);
	if (xb) SDL_UnmapGPUTransferBuffer(gpu(), xb);
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu()); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	for (int i = 0; i < n; i++) {
		int l = i / layers, f = i % layers;
		SDL_GPUTextureTransferInfo src = { .transfer_buffer = src_buf, .offset = (Uint32)(base + off[i]), .pixels_per_row = (lv[i].width + 3u) & ~3u, .rows_per_layer = (lv[i].height + 3u) & ~3u };
		SDL_GPUTextureRegion dst = { .texture = e->tex, .mip_level = (Uint32)l, .layer = (Uint32)f, .w = lv[i].width, .h = lv[i].height, .d = 1 };
		SDL_UploadToGPUTexture(cp, &src, &dst, false);
	}
	SDL_EndGPUCopyPass(cp);
	if (xb) { SDL_SubmitGPUCommandBuffer(cmd); SDL_ReleaseGPUTransferBuffer(gpu(), xb); }
	else tring_end(cmd, base, base + (uint32_t)total);
	{	/* RECOMP_GPU_DUMP_TEX for a BC texture: the GPU gets blocks, not texels -- write the software decode of level 0 (what those blocks hold, to the hardware decoder's rounding), RGBA8 as for any texture */
		static const char *dt = 0; static int dti = 0; if (!dti) { dti = 1; dt = getenv("RECOMP_GPU_DUMP_TEX"); }
		const char *path = dt ? strchr(dt, ':') : 0;
		if (path && strtoul(dt, 0, 16) == t->data) {
			uint8_t *rgba = malloc(4u * lv[0].width * lv[0].height); gfx_decode_texture_rgba8(&lv[0], rgba);
			FILE *fo = fopen(path + 1, "wb"); if (fo) { fwrite(rgba, 4, (size_t)lv[0].width * lv[0].height, fo); fclose(fo); }
			free(rgba); fprintf(stderr, "gpu: texture %#x went up as BC blocks: dumped their software decode\n", t->data);
		}
	}
	return 1;
}
/* ---- the texture staging ring: one upload transfer buffer the decoded uploads take turns in (TRING_BYTES), each upload's
 * command buffer fenced, and a region written again only once the upload that last used it has finished. A transfer
 * buffer created and released per upload and per mip level cost Killzone 1.4 ms a frame on Vulkan for its ~6 uploads
 * (0.3 on Metal; RECOMP_GPU_STATS's "gpu uploads", 2026-10-21). An upload bigger than a quarter of the ring takes buffers
 * of its own, as before. */
#define TRING_BYTES (ring_mb("RECOMP_TRING_MB", 64) << 20)   /* texture staging ring bytes (64 MB default) */
static SDL_GPUTransferBuffer *tring; static uint32_t tring_pos; static uint64_t tring_lap;
typedef struct { SDL_GPUFence *f; uint32_t lo, hi; uint64_t lap; } TringUse;
#define NTRING_USE 256
static TringUse tring_use[NTRING_USE]; static int ntring_use;
static SDL_GPUTransferBuffer *tring_map_buffer(void) { return tring; }
static uint8_t *tring_begin(uint32_t bytes, uint32_t *off) {   /* the ring mapped, *off where this upload's bytes go; 0: not through the ring */
	if (bytes > TRING_BYTES / 4) return 0;
	if (!tring) { SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = TRING_BYTES }; if (!(tring = SDL_CreateGPUTransferBuffer(gpu(), &xci))) return 0; }
	if (tring_pos + bytes > TRING_BYTES) { tring_pos = 0; tring_lap++; }
	const uint32_t lo = tring_pos, hi = lo + bytes;
	int k = 0;
	for (int i = 0; i < ntring_use; i++) {   /* an earlier lap's uploads over this region: finished first (and the finished ones dropped) */
		TringUse *u = &tring_use[i];
		if (u->lap < tring_lap && u->lo < hi && u->hi > lo) { uint64_t t0 = us_now(); SDL_WaitForGPUFences(gpu(), true, &u->f, 1); t_ring_wait += us_now() - t0; n_ring_waits++; SDL_ReleaseGPUFence(gpu(), u->f); }
		else if (SDL_QueryGPUFence(gpu(), u->f)) SDL_ReleaseGPUFence(gpu(), u->f);
		else tring_use[k++] = *u;
	}
	ntring_use = k;
	tring_pos = (hi + 255) & ~255u; *off = lo;
	return SDL_MapGPUTransferBuffer(gpu(), tring, false);
}
static void tring_end(SDL_GPUCommandBuffer *cmd, uint32_t lo, uint32_t hi) {   /* the ring unmapped and the upload's command buffer submitted, fenced */
	SDL_UnmapGPUTransferBuffer(gpu(), tring);
	SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
	if (!f) return;
	if (ntring_use == NTRING_USE) { SDL_WaitForGPUFences(gpu(), true, &tring_use[0].f, 1); SDL_ReleaseGPUFence(gpu(), tring_use[0].f); memmove(tring_use, tring_use + 1, sizeof tring_use[0] * (size_t)--ntring_use); }
	tring_use[ntring_use++] = (TringUse){ f, lo, hi, tring_lap };
}
#define TEXPACK_NO_ALPHA ((SDL_GPUTexture *)-1)   /* texpack_upload: the replacement lacks the transparency the game's has */
#define TEXPACK_LIMITED ((SDL_GPUTexture *)-2)    /* ... or doesn't fit the size cap or the budget (tex_caps.h): logged there */
/* A texture pack's replacement (texpack.c: RECOMP_TEXTURE_PACK, Vita3K's naming) for the texture about to be uploaded:
 * a DDS (BC1/BC2/BC3/BC7, every level it carries) or a PNG (one level, RGBA8) as the GPU texture, at its own size -- the
 * shaders sample by normalized coordinates, so a 1024x1024 replacement of a 256x256 texture is simply sharper. Past the
 * size cap (tex_caps.h) a DDS starts at its first level that fits and a PNG is scaled down. */
/* whether a DXT1 level has any transparent texel: a block in its 3-colour mode (colour 0 <= colour 1) using index 3 */
static int bc1_has_alpha(const uint8_t *p, size_t nblocks) {
	for (size_t b = 0; b < nblocks; b++, p += 8) {
		uint16_t c0 = (uint16_t)(p[0] | p[1] << 8), c1 = (uint16_t)(p[2] | p[3] << 8);
		if (c0 > c1) continue;
		uint32_t idx = (uint32_t)p[4] | (uint32_t)p[5] << 8 | (uint32_t)p[6] << 16 | (uint32_t)p[7] << 24;
		for (int k = 0; k < 16; k++) if (((idx >> (2 * k)) & 3) == 3) return 1;
	}
	return 0;
}
/* whether the game's texture has transparent texels (its first level): a texture pack's replacement without any is
 * refused for it -- Persona 4 Dancing's story portraits are layered, eyes and mouths drawn over the face with transparent
 * edges, and the PS4 pack's opaque DXT1 versions of those layers boxed the faces */
static int tex_has_alpha(const GfxTexture *t) {
	const uint32_t base = t->format & 0x9f000000u, w = t->width, h = t->height; const uint8_t *d = (const uint8_t *)G(t->data);
	const size_t nb = (size_t)((w + 3) / 4) * ((h + 3) / 4);
	if (base == 0x85000000u) return bc1_has_alpha(d, nb);
	if (base == 0x86000000u) { for (size_t b = 0; b < nb; b++) for (int k = 0; k < 8; k++) if (d[16 * b + k] != 0xff) return 1; return 0; }
	if (base == 0x87000000u) { for (size_t b = 0; b < nb; b++) { const uint8_t *q = d + 16 * b; if (q[0] != 0xff || q[1] != 0xff) { if (q[0] != q[1] || (q[2] | q[3] | q[4] | q[5] | q[6] | q[7])) return 1; } } return 0; }
	if ((base == 0x94000000u || base == 0x95000000u) && t->palette) { const uint8_t *pal = (const uint8_t *)G(t->palette); int n = base == 0x94000000u ? 16 : 256;
		for (int i = 0; i < n; i++) if (pal[4 * i + 3] != 0xff) return 1; return 0; }
	if (base == 0x0C000000u) { for (size_t i = 0; i < (size_t)w * h; i++) if (d[4 * i + 3] != 0xff) return 1; return 0; }
	return base == 0x02000000u || base == 0x04000000u;   /* (4444 / 1555: not looked into) */
}
static void texpack_limited(const char *path, const char *why) {
	static int told; if (told++ < 16) fprintf(stderr, "    texpack: %s: %s: the game's own texture is kept\n", path, why);
}
static SDL_GPUTexture *texpack_upload(const TexEntry *self, const char *path, int srgb, int need_alpha, uint32_t *bytes_out) {
	FILE *f = fopen(path, "rb"); if (!f) return 0;
	fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
	uint8_t *buf = n > 0 ? malloc((size_t)n) : 0;
	if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(buf); return 0; }
	fclose(f);
	SDL_GPUTexture *tex = 0;
	const size_t plen = strlen(path);
	if (plen > 4 && !strcasecmp(path + plen - 4, ".dds")) {
		if (n < 128 || memcmp(buf, "DDS ", 4)) { free(buf); return 0; }
		uint32_t h, w, mips, fcc, off = 128; memcpy(&h, buf + 12, 4); memcpy(&w, buf + 16, 4); memcpy(&mips, buf + 28, 4); memcpy(&fcc, buf + 84, 4);
		if (!mips) mips = 1;
		SDL_GPUTextureFormat fmt = SDL_GPU_TEXTUREFORMAT_INVALID; uint32_t blk = 0;
		if (!memcmp(buf + 84, "DXT1", 4)) { fmt = srgb ? SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM; blk = 8; }
		else if (!memcmp(buf + 84, "DXT3", 4)) { fmt = srgb ? SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM; blk = 16; }
		else if (!memcmp(buf + 84, "DXT5", 4)) { fmt = srgb ? SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM; blk = 16; }
		else if (!memcmp(buf + 84, "DX10", 4) && n >= 148) {
			uint32_t dxgi; memcpy(&dxgi, buf + 128, 4); off = 148;
			if (dxgi == 71 || dxgi == 72) { fmt = dxgi == 72 || srgb ? SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM; blk = 8; }
			else if (dxgi == 74 || dxgi == 75) { fmt = dxgi == 75 || srgb ? SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM; blk = 16; }
			else if (dxgi == 77 || dxgi == 78) { fmt = dxgi == 78 || srgb ? SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM; blk = 16; }
			else if (dxgi == 98 || dxgi == 99) { fmt = dxgi == 99 || srgb ? SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM; blk = 16; }
		}
		(void)fcc;
		if (fmt == SDL_GPU_TEXTUREFORMAT_INVALID || !w || !h) { fprintf(stderr, "    texpack: %s: a DDS format this doesn't read\n", path); free(buf); return 0; }
		if (!SDL_GPUTextureSupportsFormat(gpu(), fmt, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)) { fprintf(stderr, "    texpack: %s: this GPU can't sample the DDS file's block format (Arm Mali has no BC textures): the game's own texture is kept; a PNG replacement works\n", path); free(buf); return 0; }
		uint32_t total = 0, lv = 0;
		for (uint32_t l = 0, lw = w, lh = h; l < mips; l++, lw = lw > 1 ? lw / 2 : 1, lh = lh > 1 ? lh / 2 : 1) {
			uint32_t sz = ((lw + 3) / 4) * ((lh + 3) / 4) * blk; if (off + total + sz > (uint32_t)n) break; total += sz; lv++;
		}
		if (!lv) { free(buf); return 0; }
		if (need_alpha && blk == 8 && !bc1_has_alpha(buf + off, (size_t)((w + 3) / 4) * ((h + 3) / 4))) { free(buf); return TEXPACK_NO_ALPHA; }   /* (opaque: refused, see tex_has_alpha) */
		{	const int skip = tex_caps_skip_levels(w, h, lv, tex_caps()->max_side);
			if (skip < 0) { texpack_limited(path, "larger than the size cap, and the DDS has no mip level within it"); free(buf); return TEXPACK_LIMITED; }
			for (int l = 0; l < skip; l++, w = w > 1 ? w / 2 : 1, h = h > 1 ? h / 2 : 1, lv--) { const uint32_t sz = ((w + 3) / 4) * ((h + 3) / 4) * blk; off += sz; total -= sz; }
		}
		if (!pack_admit(self, total)) { texpack_limited(path, "over the replacement budget"); free(buf); return TEXPACK_LIMITED; }
		SDL_GPUTextureCreateInfo ci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = fmt, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = w, .height = h, .layer_count_or_depth = 1, .num_levels = lv, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		tex = SDL_CreateGPUTexture(gpu(), &ci);
		SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = total };
		SDL_GPUTransferBuffer *xb = tex ? SDL_CreateGPUTransferBuffer(gpu(), &xci) : 0;
		void *map = xb ? SDL_MapGPUTransferBuffer(gpu(), xb, false) : 0;
		if (!map) { if (xb) SDL_ReleaseGPUTransferBuffer(gpu(), xb); if (tex) SDL_ReleaseGPUTexture(gpu(), tex); free(buf); return 0; }
		memcpy(map, buf + off, total); SDL_UnmapGPUTransferBuffer(gpu(), xb);
		SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu()); SDL_GPUCopyPass *cp = cmd ? SDL_BeginGPUCopyPass(cmd) : 0;
		if (cp) {
			uint32_t o = 0;
			for (uint32_t l = 0, lw = w, lh = h; l < lv; l++, lw = lw > 1 ? lw / 2 : 1, lh = lh > 1 ? lh / 2 : 1) {
				SDL_GPUTextureTransferInfo src = { .transfer_buffer = xb, .offset = o, .pixels_per_row = (lw + 3) & ~3u, .rows_per_layer = (lh + 3) & ~3u };
				SDL_GPUTextureRegion dst = { .texture = tex, .mip_level = l, .w = lw, .h = lh, .d = 1 };
				SDL_UploadToGPUTexture(cp, &src, &dst, false);
				o += ((lw + 3) / 4) * ((lh + 3) / 4) * blk;
			}
			SDL_EndGPUCopyPass(cp); gpu_submit(cmd);
		} else { if (cmd) gpu_submit(cmd); SDL_ReleaseGPUTexture(gpu(), tex); tex = 0; }
		SDL_ReleaseGPUTransferBuffer(gpu(), xb);
		if (bytes_out) *bytes_out = total;
	} else {   /* a PNG: one level, RGBA8 */
		SDL_IOStream *io = SDL_IOFromConstMem(buf, (size_t)n);
		SDL_Surface *sf = io ? SDL_LoadPNG_IO(io, true) : 0;
		SDL_Surface *rgba = sf ? SDL_ConvertSurface(sf, SDL_PIXELFORMAT_ABGR8888) : 0;
		if (sf) SDL_DestroySurface(sf);
		if (rgba && need_alpha) {   /* (opaque: refused, see tex_has_alpha) */
			int any = 0; for (int y = 0; y < rgba->h && !any; y++) { const uint8_t *row = (const uint8_t *)rgba->pixels + (size_t)rgba->pitch * y; for (int x = 0; x < rgba->w; x++) if (row[4 * x + 3] != 0xff) { any = 1; break; } }
			if (!any) { SDL_DestroySurface(rgba); free(buf); return TEXPACK_NO_ALPHA; }
		}
		for (uint32_t nw, nh; rgba && tex_caps_downscale_step((uint32_t)rgba->w, (uint32_t)rgba->h, tex_caps()->max_side, &nw, &nh); ) {
			SDL_Surface *small = SDL_ScaleSurface(rgba, (int)nw, (int)nh, SDL_SCALEMODE_LINEAR);
			SDL_DestroySurface(rgba); rgba = small;
		}
		if (rgba && !pack_admit(self, 4ull * (uint32_t)rgba->w * (uint32_t)rgba->h)) { texpack_limited(path, "over the replacement budget"); SDL_DestroySurface(rgba); free(buf); return TEXPACK_LIMITED; }
		if (rgba) {
			uint32_t w = (uint32_t)rgba->w, h = (uint32_t)rgba->h;
			SDL_GPUTextureCreateInfo ci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = srgb ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
			tex = SDL_CreateGPUTexture(gpu(), &ci);
			SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 4 * w * h };
			SDL_GPUTransferBuffer *xb = tex ? SDL_CreateGPUTransferBuffer(gpu(), &xci) : 0;
			uint8_t *map = xb ? SDL_MapGPUTransferBuffer(gpu(), xb, false) : 0;
			if (map) {
				for (uint32_t y = 0; y < h; y++) memcpy(map + 4 * w * y, (uint8_t *)rgba->pixels + (size_t)rgba->pitch * y, 4 * w);
				SDL_UnmapGPUTransferBuffer(gpu(), xb);
				SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu()); SDL_GPUCopyPass *cp = cmd ? SDL_BeginGPUCopyPass(cmd) : 0;
				if (cp) { SDL_GPUTextureTransferInfo src = { .transfer_buffer = xb, .pixels_per_row = w, .rows_per_layer = h }; SDL_GPUTextureRegion dst = { .texture = tex, .w = w, .h = h, .d = 1 };
					SDL_UploadToGPUTexture(cp, &src, &dst, false); SDL_EndGPUCopyPass(cp); gpu_submit(cmd); }
				else { if (cmd) gpu_submit(cmd); SDL_ReleaseGPUTexture(gpu(), tex); tex = 0; }
				if (bytes_out) *bytes_out = 4 * w * h;
			} else if (tex) { SDL_ReleaseGPUTexture(gpu(), tex); tex = 0; }
			if (xb) SDL_ReleaseGPUTransferBuffer(gpu(), xb);
			SDL_DestroySurface(rgba);
		}
	}
	free(buf);
	return tex;
}
/* Senran v13 GPU YUV conversion: a YUV420P2 (0x90, interleaved chroma) / P3 (0x91, planar chroma)
 * texture, layout 0, one level, no gamma, swizzle 0-3 (full range and U/V order are the shader's
 * uniforms) goes up as its raw planes -- Y as R8, P2's chroma as R8G8, P3's two chroma planes as
 * R8 each, in shared plane textures remade only when the size changes -- one memcpy of the whole
 * guest span into the staging ring, and the aux pass (mode 0, gfx_soft.c's BT.601 arithmetic)
 * converts into e->tex, made SAMPLER|COLOR_TARGET for it. Anything else, a format the device
 * won't sample/render, no ring room or a failed pass: 0, and the CPU decode below runs as before.
 * The planes and the conversion share one command buffer (copy pass, then render pass), submitted
 * through the ring's fence, so a later draw sampling e->tex is ordered after it on the same queue. */
static int upload_texture_yuv(TexEntry *e, const GfxTexture *t, int levels) {
	static int off = -1, supported = -1;
	if (off < 0) off = getenv("RECOMP_GPU_NO_YUV") != 0;
	const uint32_t base = t->format >> 24, sw = (t->format >> 12) & 7;
	const uint32_t st = (t->format & 0xfff) ? (t->format & 0xfff) : ((t->width + 7u) & ~7u);   /* gfx_soft.c's tex_stride */
	const uint32_t w = t->width, h = t->height, cw = (w + 1) / 2, ch = (h + 1) / 2;
	if (off || (base != 0x90 && base != 0x91) || ((t->u_mode >> 4) & 3) != 0 || levels != 1 || GFX_TEX_GAMMA(t->format) || sw > 3
	    || !w || !h || (st & 1) || st < w || st / 2 < cw)
		return 0;
	if (supported < 0) {
		supported = SDL_GPUTextureSupportsFormat(gpu(), SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)
		         && SDL_GPUTextureSupportsFormat(gpu(), SDL_GPU_TEXTUREFORMAT_R8G8_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)
		         && SDL_GPUTextureSupportsFormat(gpu(), SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
		if (!supported) fprintf(stderr, "    gpu: R8/R8G8 sampling or RGBA8 render target unsupported: YUV textures decode on the CPU\n");
	}
	if (!supported) return 0;
	const int planar = base == 0x91;
	const uint32_t ybytes = st * h, cbytes = planar ? (st / 2) * ch : st * ch;
	const uint32_t total = ybytes + (planar ? 2 * cbytes : cbytes);
	if (!e->tex || !e->yuv_gpu || e->bc) {   /* a tex made SAMPLER-only (the decode path) can't be the conversion's target */
		if (e->tex) { SDL_ReleaseGPUTexture(gpu(), e->tex); e->tex = 0; }
		SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
			.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, .width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		e->tex = SDL_CreateGPUTexture(gpu(), &tci);
		if (!e->tex) { fprintf(stderr, "    gpu: YUV texture %ux%u: SDL_CreateGPUTexture failed: %s (CPU decode)\n", w, h, SDL_GetError()); return 0; }
		e->yuv_gpu = 1; e->bc = 0;
	}
	static SDL_GPUTexture *plane[3]; static uint32_t plane_w[3], plane_h[3]; static SDL_GPUTextureFormat plane_fmt[3];
	const struct { SDL_GPUTextureFormat fmt; uint32_t w, h, off, row; } pl[3] = {
		{ SDL_GPU_TEXTUREFORMAT_R8_UNORM, w, h, 0, st },
		{ planar ? SDL_GPU_TEXTUREFORMAT_R8_UNORM : SDL_GPU_TEXTUREFORMAT_R8G8_UNORM, cw, ch, ybytes, st / 2 },
		{ SDL_GPU_TEXTUREFORMAT_R8_UNORM, cw, ch, ybytes + cbytes, st / 2 },
	};
	const int npl = planar ? 3 : 2;
	for (int i = 0; i < npl; i++) {
		if (plane[i] && (plane_w[i] != pl[i].w || plane_h[i] != pl[i].h || plane_fmt[i] != pl[i].fmt)) { SDL_ReleaseGPUTexture(gpu(), plane[i]); plane[i] = 0; }
		if (!plane[i]) {
			SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = pl[i].fmt, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
				.width = pl[i].w, .height = pl[i].h, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
			plane[i] = SDL_CreateGPUTexture(gpu(), &tci);
			if (!plane[i]) { fprintf(stderr, "    gpu: YUV plane %ux%u fmt %d: SDL_CreateGPUTexture failed: %s (CPU decode)\n", pl[i].w, pl[i].h, (int)pl[i].fmt, SDL_GetError()); return 0; }
			plane_w[i] = pl[i].w; plane_h[i] = pl[i].h; plane_fmt[i] = pl[i].fmt;
		}
	}
	uint32_t ring_off; uint64_t tx0 = us_now();
	uint8_t *map = tring_begin(total, &ring_off);
	t_up_xfer += us_now() - tx0;
	if (!map) return 0;   /* bigger than the ring takes: the CPU decode */
	memcpy(map + ring_off, G(t->data), total);   /* the whole span: Y rows, then chroma, as the guest laid it out */
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	for (int i = 0; i < npl; i++) {
		SDL_GPUTextureTransferInfo src = { .transfer_buffer = tring, .offset = ring_off + pl[i].off, .pixels_per_row = pl[i].row, .rows_per_layer = pl[i].h };
		SDL_GPUTextureRegion dst = { .texture = plane[i], .w = pl[i].w, .h = pl[i].h, .d = 1 };
		SDL_UploadToGPUTexture(cp, &src, &dst, false);
	}
	SDL_EndGPUCopyPass(cp);
	AuxU u = { { 0, sw >= 2, sw & 1, (uint32_t)planar }, { 0, 0, 0, 0 } };
	const int ok = aux_pass(cmd, e->tex, w, h, plane[0], plane[1], planar ? plane[2] : dummy_texture(), &u, 0,
	                        SDL_GPU_LOADOP_DONT_CARE, 0, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
	tring_end(cmd, ring_off, ring_off + total);   /* unmaps, submits, fences the ring region either way */
	if (!ok) return 0;   /* e->tex untouched: the CPU decode uploads into it */
	od_stats.yuv_uploads++;
	static int told; if (!told++) fprintf(stderr, "    gpu: YUV420P2/P3 textures convert on the GPU (RECOMP_GPU_NO_YUV=1: CPU decode)\n");
	return 1;
}
static void upload_texture(TexEntry *e, const GfxTexture *t) {
	int cube = ((t->u_mode >> 4) & 3) == 3, levels = cube ? gfx_texture_cube_levels(t) : gfx_texture_levels(t), layers = cube ? 6 : 1;
	const int old_levels = e->levels;
	e->chash = hash_bytes(G(t->data), e->span); e->levels = levels;   /* what the GPU texture holds (~10 us for 256 KB) */
	int wide = tex_wide(t->format); uint32_t bpp = wide ? 16 : 4;
	batch_retire(e->tex, "texture re-upload");   /* its own command buffer runs before the pending draws that sampled the old content */
	pass_count_upload();
	/* the same address, format and size with another mip count (Persona 4 Dancing's costumes: each one loaded over the
	 * last): the texture object was made with the old count, and a level past its end is no subresource at all (a crash
	 * inside SDL_UploadToGPUTexture on Vulkan) -- a new object */
	if (e->tex && old_levels != levels) {
		static int told; if (told++ < 8) fprintf(stderr, "    gpu: texture %#x %ux%u fmt %#x: %d mip levels now (%d before): a new texture object\n", t->data, t->width, t->height, t->format, levels, old_levels);
		SDL_ReleaseGPUTexture(gpu(), e->tex); e->tex = 0; e->bc = 0; e->yuv_gpu = 0;
		tex_release_samplers(e);   /* Senran v27: sampler aniso gating depends on the level count */
	}
	if (e->tex && e->rep) { SDL_ReleaseGPUTexture(gpu(), e->tex); e->tex = 0; e->bc = 0; e->yuv_gpu = 0; }   /* (a replacement: the new bytes may be another texture's, or the game's own again) */
	e->rep = 0; pack_release(e);
	if (!cube && texpack_on()) {   /* a texture pack's replacement for these bytes (texpack.c) */
		const uint64_t h = texpack_hash(t); const char *path = texpack_find(h);
		if (path) {
			uint32_t nb = 0; SDL_GPUTexture *rt = texpack_upload(e, path, GFX_TEX_GAMMA(t->format) != 0, tex_has_alpha(t), &nb);
			if (rt == TEXPACK_LIMITED) { rt = 0; path = 0; }
			if (rt == TEXPACK_NO_ALPHA) {   /* the game's texture has transparency the replacement lacks: the game's own kept */
				static int nref; if (nref++ < 16) fprintf(stderr, "    texpack: %016llX (texture %#x %ux%u fmt %#x) has transparent texels its replacement lacks: the game's own kept\n", (unsigned long long)h, t->data, t->width, t->height, t->format);
				rt = 0; path = 0;
			}
			if (rt) {
				if (e->tex) SDL_ReleaseGPUTexture(gpu(), e->tex);
				e->tex = rt; e->rep = 1; e->bc = 0; e->rbytes = nb; pack_bytes += nb; e->layout = (t->u_mode >> 4) & 3; n_tex_uploads++;
				static int told; if (told++ < 16) fprintf(stderr, "    texpack: %016llX (texture %#x %ux%u) -> %s\n", (unsigned long long)h, t->data, t->width, t->height, path);
				return;
			}
			static int bad; if (path && bad++ < 8) fprintf(stderr, "    texpack: %s couldn't be loaded\n", path);
		}
	}
	e->layout = (t->u_mode >> 4) & 3;
	n_tex_uploads++;
	if (!cube && upload_texture_yuv(e, t, levels)) return;   /* Senran v13: YUV420P2/P3 converted on the GPU */
	SDL_GPUTextureFormat bc = tex_bc_format(t, cube);
	if (bc != SDL_GPU_TEXTUREFORMAT_INVALID) {
		/* the cache re-uploads in place only for the same address/format/size, which makes the same
		 * decision -- unless creating the BC object failed the first time and the entry went RGBA */
		if (e->tex && !e->bc) goto decode;
		if (!e->tex) {
			SDL_GPUTextureCreateInfo tci = { .type = cube ? SDL_GPU_TEXTURETYPE_2D_ARRAY : SDL_GPU_TEXTURETYPE_2D, .format = bc,
				.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = t->width, .height = t->height, .layer_count_or_depth = (Uint32)layers, .num_levels = (Uint32)levels, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
			e->tex = SDL_CreateGPUTexture(gpu(), &tci);
			if (!e->tex) fprintf(stderr, "    gpu: BC texture %ux%u fmt %#x layout %d: SDL_CreateGPUTexture failed (%s): decoding it instead\n", t->width, t->height, t->format, e->layout, SDL_GetError());
			e->bc = e->tex != 0;
		}
		if (e->tex) {   /* (a failed upload -- no transfer memory -- leaves it unfilled, as the decode path's would) */
			if (upload_texture_bc(e, t, cube, levels, layers)) n_tex_bc++;
			else fprintf(stderr, "    gpu: BC texture %#x: no transfer buffer (%s)\n", t->data, SDL_GetError());
			return;
		}
	}
decode:
	if (!e->tex) {
		SDL_GPUTextureCreateInfo tci = { .type = cube ? SDL_GPU_TEXTURETYPE_2D_ARRAY : SDL_GPU_TEXTURETYPE_2D, .format = wide ? SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
			.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = t->width, .height = t->height, .layer_count_or_depth = (Uint32)layers, .num_levels = (Uint32)levels, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		e->tex = SDL_CreateGPUTexture(gpu(), &tci); e->yuv_gpu = 0;
		if (!e->tex) { fprintf(stderr, "    gpu: texture %ux%u fmt %#x layout %d: SDL_CreateGPUTexture failed: %s\n", t->width, t->height, t->format, e->layout, SDL_GetError()); return; }
	}
	{	/* through the staging ring: each level decoded straight into it */
		uint32_t total = 0;
		for (int l = 0; l < levels; l++) for (int f = 0; f < layers; f++) { GfxTexture lv; if (cube) gfx_texture_face_level(t, f, l, &lv); else gfx_texture_level(t, l, &lv); total += (bpp * lv.width * lv.height + 15) & ~15u; }
		uint32_t base; uint64_t tx0 = us_now();
		uint8_t *map = tring_begin(total, &base);
		t_up_xfer += us_now() - tx0;
		if (map) {
			uint64_t tu0 = us_now();
			SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu()); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
			t_up_submit += us_now() - tu0;
			uint32_t off = base;
			for (int l = 0; l < levels; l++) for (int f = 0; f < layers; f++) {
				GfxTexture lv; if (cube) gfx_texture_face_level(t, f, l, &lv); else gfx_texture_level(t, l, &lv);
				uint64_t td0 = us_now();
				if (wide) gfx_decode_texture_f32(&lv, (float *)(map + off)); else gfx_decode_texture_rgba8(&lv, map + off);
				t_up_decode += us_now() - td0;
				{	static const char *dt = 0; static int dti = 0; if (!dti) { dti = 1; dt = getenv("RECOMP_GPU_DUMP_TEX"); }   /* (as the path below: level 0 as the GPU receives it) */
					const char *path = dt ? strchr(dt, ':') : 0;
					if (path && l == 0 && f == 0 && strtoul(dt, 0, 16) == t->data) { FILE *o = fopen(path + 1, "wb"); if (o) { fwrite(map + off, bpp, (size_t)lv.width * lv.height, o); fclose(o); } }
				}
				SDL_GPUTextureTransferInfo src = { .transfer_buffer = tring, .offset = off, .pixels_per_row = lv.width, .rows_per_layer = lv.height };
				SDL_GPUTextureRegion dst = { .texture = e->tex, .mip_level = (Uint32)l, .layer = (Uint32)f, .w = lv.width, .h = lv.height, .d = 1 };
				SDL_UploadToGPUTexture(cp, &src, &dst, false);
				off += (bpp * lv.width * lv.height + 15) & ~15u;
			}
			uint64_t ts0 = us_now();
			SDL_EndGPUCopyPass(cp); tring_end(cmd, base, base + total);
			t_up_submit += us_now() - ts0;
			return;
		}
	}
	uint8_t *rgba = malloc((size_t)bpp * t->width * t->height);
	if (!rgba) { oom_log("texture upload decode", (size_t)bpp * t->width * t->height); return; }   /* Senran v36 */
	/* one transfer buffer per upload: re-mapping a single buffer with `cycle` inside one copy pass
	 * left every upload after the first reading uninitialised memory (the cube faces came out as
	 * Metal's magenta fill; mip levels past 0 the same way) -- the buffers are released once the
	 * command buffer is submitted */
	SDL_GPUTransferBuffer *xbs[6 * 16]; int nxb = 0;
	uint64_t tu0 = us_now();
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu()); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	t_up_submit += us_now() - tu0;
	for (int l = 0; l < levels; l++) for (int f = 0; f < layers; f++) {
		GfxTexture lv; if (cube) gfx_texture_face_level(t, f, l, &lv); else gfx_texture_level(t, l, &lv);
		uint64_t td0 = us_now();
		if (wide) gfx_decode_texture_f32(&lv, (float *)rgba); else gfx_decode_texture_rgba8(&lv, rgba);
		t_up_decode += us_now() - td0;
		{	/* RECOMP_GPU_DUMP_TEX=hexaddr:path: that texture's level 0 as the GPU receives it (RGBA floats when wide, RGBA8 otherwise) -- gfxreplay's RECOMP_REPLAY_TEX writes the software sampler's view of the same texture, for a byte-level comparison */
			static const char *dt = 0; static int dti = 0; if (!dti) { dti = 1; dt = getenv("RECOMP_GPU_DUMP_TEX"); }
			const char *path = dt ? strchr(dt, ':') : 0;
			if (path && l == 0 && f == 0 && strtoul(dt, 0, 16) == t->data) { FILE *o = fopen(path + 1, "wb"); if (o) { fwrite(rgba, bpp, (size_t)lv.width * lv.height, o); fclose(o); } }
		}
		uint64_t tx0 = us_now();
		SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bpp * lv.width * lv.height };
		SDL_GPUTransferBuffer *xb = SDL_CreateGPUTransferBuffer(gpu(), &xci);
		if (!xb || nxb >= 6 * 16) break;
		xbs[nxb++] = xb;
		void *map = SDL_MapGPUTransferBuffer(gpu(), xb, false); memcpy(map, rgba, (size_t)bpp * lv.width * lv.height); SDL_UnmapGPUTransferBuffer(gpu(), xb);
		t_up_xfer += us_now() - tx0;
		SDL_GPUTextureTransferInfo src = { .transfer_buffer = xb, .pixels_per_row = lv.width, .rows_per_layer = lv.height };
		SDL_GPUTextureRegion dst = { .texture = e->tex, .mip_level = (Uint32)l, .layer = (Uint32)f, .w = lv.width, .h = lv.height, .d = 1 };
		SDL_UploadToGPUTexture(cp, &src, &dst, false);
	}
	uint64_t ts0 = us_now();
	SDL_EndGPUCopyPass(cp); SDL_SubmitGPUCommandBuffer(cmd);
	for (int i = 0; i < nxb; i++) SDL_ReleaseGPUTransferBuffer(gpu(), xbs[i]);
	t_up_submit += us_now() - ts0;
	free(rgba);
}
/* TexEntry.bytes, and the table's total: its GPU texture's size, about (BC counted at a byte a texel, the most it takes; mips
 * a third more) */
static void tex_account(TexEntry *e) {
	const uint64_t px = (uint64_t)e->width * e->height * (e->layout == 3 ? 6 : 1);
	const uint64_t b = e->tex ? (e->bc ? px : px * (tex_wide(e->format) ? 16 : 4)) * 4 / 3 : 0;
	tex_bytes += b - e->bytes; e->bytes = b;
}
/* ---- change detection. The CPU rewrites textures in place -- Unit 13 draws its menu text into a
 * glyph atlas between frames (a 4 KB-prefix hash missed that: no menu text) -- and a texture the
 * CPU changed must be re-uploaded before the first draw that samples it. Hashing every bound
 * texture whole once a frame did that, at 27 ms of host time on the heavy level frame (frame_757).
 * Now the host pages under each cached texture are read-only (guestwatch.c): the first write to
 * one faults and stamps it with the guest write clock, and a bind costs a load of that clock while
 * nothing is written; after a write only the textures with a page stamped since their last check
 * re-hash, and only those pages (a content hash per page: a write to other data sharing a
 * texture's first or last page re-hashes one page and uploads nothing). The check runs at every
 * bind, not once a frame, so a CPU write between two draws is seen by the second -- what the
 * software path, reading memory at each draw, sees. RECOMP_GPU_NO_TEX_WATCH=1: every texture
 * hashed once a frame as before (still per page, on the faster hash);
 * RECOMP_GPU_TEX_WATCH_VERIFY=1: every watched texture is also hashed whole once a frame and a
 * change the watch didn't flag is reported -- the check that no host write path was missed. */
static int tex_verify(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_GPU_TEX_WATCH_VERIFY") != 0; return v; }
static uint32_t n_tex_binds, n_tex_checked, n_tex_changed, n_tex_new, n_tex_moved, n_tex_missed, n_tex_deferred; static uint64_t n_pages_hashed;
/* the guest bytes a texture's decode reads: every mip level (gfx_soft.c's chain addressing: the
 * level after the last starts where the texture ends), the six faces of a cube, the rows of a
 * strided one, block-compressed ones by whole blocks. (The 4 MB-capped w*h*4 bytes hashed before
 * missed the mip tail of RGBA8 textures and ran 2-8x past the end of the 1- and 2-byte and
 * block-compressed formats into unrelated memory, re-uploading on writes that weren't theirs.) */
static uint32_t tex_span(const GfxTexture *t) {
	GfxTexture x; int layout = (t->u_mode >> 4) & 3;
	if (layout == 3) gfx_texture_face(t, 6, &x);
	else if (t->format & 0xfff) { int b = gfx_texture_bpp(t); return (uint32_t)(t->format & 0xfff) * t->height * (uint32_t)(b ? b : 4); }   /* strided linear: level 0 only, stride x height texels. (Measured as one cube face it came out a whole power-of-two mip chain -- Killzone's 240x136 quarter-res depth, stride 256, as 0x55800 bytes: it "overlapped" the colour target after it, downloaded at each of its 5 binds a frame) */
	else gfx_texture_level(t, gfx_texture_levels(t), &x);
	return x.data - t->data;
}
static uint32_t tex_pages(uint32_t addr, uint32_t span) { int sh = gwatch_page_shift(); return span ? (uint32_t)((((uint64_t)addr + span - 1) >> sh) - (addr >> sh) + 1) : 0; }
/* re-hash e's pages -- every one (`all`), or those stamped after `since` -- against the stored
 * hashes; returns how many changed. With `watched`, a changed page that was not stamped is counted
 * in *missed (RECOMP_GPU_TEX_WATCH_VERIFY: a host write that went round the watch). */
static uint32_t tex_rehash(TexEntry *e, int all, int watched, uint32_t since, uint32_t *missed) {
	int sh = gwatch_page_shift(); uint32_t p0 = e->addr >> sh, changed = 0;
	uint64_t end = (uint64_t)e->addr + e->span;
	for (uint32_t i = 0; i < e->nph; i++) {
		int flagged = watched && gwatch_page_clock(p0 + i) > since;
		if (!all && !flagged) continue;
		uint64_t lo = (uint64_t)(p0 + i) << sh, hi = lo + ((uint64_t)1 << sh);
		if (lo < e->addr) lo = e->addr;
		if (hi > end) hi = end;
		uint64_t h = hash_bytes(G((uint32_t)lo), (size_t)(hi - lo)); n_pages_hashed++;
		if (h != e->ph[i]) { e->ph[i] = h; changed++; if (watched && !flagged) (*missed)++; }
	}
	return changed;
}
/* watched or hot: a write fault costs ~6 us a page, hashing a 16 KB page ~0.7 us -- so a texture
 * with more than a quarter of its pages rewritten in each of 3 consecutive frames (a movie frame, a
 * CPU-animated texture) stops being watched and is hashed whole at its first bind of each frame
 * instead (staleness: none across frames -- the first draw of a frame sees whatever the CPU wrote
 * before it -- but a write between two draws of one frame is seen only next frame, as before
 * this cache had a watch), until 30 frames in a row find it unchanged */
static void tex_policy(TexEntry *e, uint32_t changed) {
	if (!e->hot) {
		if (!changed || changed * 4 <= e->nph || e->big_frame == gpu_frame_no + 1) return;
		e->streak = e->big_frame == gpu_frame_no ? e->streak + 1 : 1; e->big_frame = gpu_frame_no + 1;
		if (e->streak >= 3) { e->hot = 1; e->calm = 0; if (trace_sync()) fprintf(stderr, "gpu trace: texture %#x %ux%u rewritten every frame: hashed each frame, not watched\n", e->addr, e->width, e->height); }
	} else {
		e->calm = changed ? 0 : e->calm + 1;
		if (e->calm >= 30) { e->hot = 0; e->streak = 0; e->full = 1; if (trace_sync()) fprintf(stderr, "gpu trace: texture %#x %ux%u stable again: watched\n", e->addr, e->width, e->height); }
	}
}
/* Senran v86 strict texture budget: admission already evicts to 90% when a
 * NEW entry is needed over budget, but the upload that follows (or a changed
 * texture growing) could leave tex_bytes above budget until the next new
 * texture -- the cache settled over its cap in long sessions. After an
 * upload, if over budget, evict least-recently-used entries not touched
 * this frame (checked_frame, as admission) down to 90%. The just-uploaded
 * entry is this frame's, so it is never a victim; a frame whose own
 * textures exceed the budget keeps them (thrash guard unchanged).
 * RECOMP_TEX_BUDGET_TRIM=0 restores admission-only eviction. */
/* v156 exit/transition freeze: eviction used to rescan the whole texture
 * table (up to MAXTEX 4096) for EVERY victim, and admission+trim both did
 * it per new texture -- at a small budget (160 MB) a scene load evicting
 * hundreds of entries paid O(victims x entries) on the render thread while
 * the white fade was up (audio, on its own thread, kept playing). One
 * collect+sort by LRU, then evict in order: same victims, same 90% target,
 * O(n log n) once per call. Counters in the gpu mem line prove it. */
static int tex_evict_cmp(const void *a, const void *b) {
	const TexEntry *x = *(TexEntry *const *)a, *y = *(TexEntry *const *)b;
	return x->used < y->used ? -1 : x->used > y->used ? 1 : 0;
}
static void tex_evict_to_budget(TexEntry *keep, int count_trim) {
	if (tex_bytes <= tex_budget() * 9 / 10) return;
	uint64_t t0 = plat_now_us(); n_tex_evict_calls++;
	static TexEntry *cand[MAXTEX]; int nc = 0;
	for (int i = 1; i < ntextures; i++) { TexEntry *x = &textures[i];
		if (x == keep || !x->tex || x->checked_frame == gpu_frame_no + 1) continue;
		cand[nc++] = x; }
	qsort(cand, (size_t)nc, sizeof *cand, tex_evict_cmp);
	for (int i = 0; i < nc && tex_bytes > tex_budget() * 9 / 10; i++) {
		TexEntry *v = cand[i];
		if (count_trim) { n_tex_trim_evict++; n_tex_trim_bytes += v->bytes; }
		n_tex_evict_total++;
		tex_bytes -= v->bytes; v->bytes = 0; pack_release(v);
		batch_retire(v->tex, "texture released");
		SDL_ReleaseGPUTexture(gpu(), v->tex); v->tex = 0;
		for (int a = 0; a < 4; a++) for (int b = 0; b < 2; b++) for (int c = 0; c < 3; c++) for (int d = 0; d < 3; d++) if (v->samp[a][b][c][d]) { SDL_ReleaseGPUSampler(gpu(), v->samp[a][b][c][d]); v->samp[a][b][c][d] = 0; }
		free(v->ph); v->ph = 0; v->addr = 0; v->used = 0;
	}
	t_tex_evict_us += plat_now_us() - t0;
}
static void tex_budget_trim(void) {
	if (!tex_trim_on() || tex_bytes <= tex_budget()) return;
	tex_evict_to_budget(0, 1);
}
static TexEntry *get_texture(const GfxTexture *t) {
	uint64_t th0 = us_now();
	int layout = (t->u_mode >> 4) & 3, watch = gwatch_on();
	n_tex_binds++;
	TexEntry *e = 0;   /* one entry per (address, format, size): a layout change re-decodes it in place */
	const uint32_t key = tex_key(t);
	#define TEX_MATCH(x) ((x)->addr == t->data && (x)->format == t->format && (x)->width == t->width && (x)->height == t->height && (x)->palette == t->palette)
	{ const uint16_t *set = tex_index[tex_index_set(key)];
	  for (int w = 0; w < tex_index_ways(tex_index_4way()); w++) { int hint = set[w] - 1;
		if (hint >= 0 && hint < ntextures && TEX_MATCH(&textures[hint])) { e = &textures[hint]; n_texidx_hit++; break; } } }
	if (!e) { n_texidx_scan++;
		for (int i = 0; i < ntextures; i++) { TexEntry *x = &textures[i]; n_texidx_scan_entries++;
			if (TEX_MATCH(x)) { e = x; tex_index_store(tex_index, key, (uint16_t)(i + 1), tex_index_4way()); break; } } }
	#undef TEX_MATCH
	if (e && e->ph && e->layout == layout && !e->full) {   /* the common case: nothing written over it since its last check */
		int fresh = watch && !e->hot ? gwatch_unchanged(e->addr, e->span, &e->wclock) && (!tex_verify() || e->checked_frame == gpu_frame_no + 1)
		                             : e->checked_frame == gpu_frame_no + 1;   /* hot, or no watch: once a frame */
		/* a texture whose pages keep being written within a frame (a page it shares with data the game
		 * rewrites between draws) re-checks at most 4 times a frame -- a fault and a page hash each;
		 * its later binds that frame use what was uploaded, and the stamps left open bring the first
		 * bind of the next frame back here (the once-a-frame guarantee) */
		if (!fresh && watch && !e->hot && !tex_verify() && e->chk_frame == gpu_frame_no + 1 && e->nchk >= 4) { fresh = 1; n_tex_deferred++; }
		if (fresh) { e->used = ++tex_clock; t_texhash += us_now() - th0; return e; }
	}
	uint32_t span = tex_span(t);
	if (e && e->ph && e->layout == layout && e->span == span) {
		/* a re-check: the pages stamped since the last one; every page when the texture isn't watched,
		 * after a target download over it (`stale`) or coming back from hot */
		int watched = watch && !e->hot && !e->full, all = !watched || tex_verify();
		uint32_t since = e->wclock, missed = 0;
		if (watch && !e->hot) e->wclock = gwatch_protect(e->addr, e->span);   /* closed again BEFORE the bytes are read: a write from here on gets a newer stamp */
		uint32_t changed = tex_rehash(e, all, watched, since, &missed);
		n_tex_checked++;
		if (e->chk_frame != gpu_frame_no + 1) { e->chk_frame = gpu_frame_no + 1; e->nchk = 0; }
		e->nchk++;
		if (missed) { n_tex_missed++; fprintf(stderr, "    gpu: texture watch MISSED a write: texture %#x fmt %#x %ux%u, %u of %u pages changed unflagged\n", t->data, t->format, t->width, t->height, missed, e->nph); }
		tex_policy(e, changed);
		e->full = 0; e->checked_frame = gpu_frame_no + 1; e->used = ++tex_clock;
		t_texhash += us_now() - th0;
		/* unchanged: written with the same bytes, or only the other data sharing its first/last
		 * page; `stale` likewise only forces this check -- a static render target viewed as a
		 * texture every frame was re-decoded and re-uploaded every frame */
		if (!changed) { e->stale = 0; return e; }
		if (trace_sync()) fprintf(stderr, "gpu trace: texture %#x fmt %#x %ux%u u%#x re-uploaded: %s (%u of %u pages)\n", t->data, t->format, t->width, t->height, t->u_mode, e->stale ? "a target came down over it and its bytes changed" : "its bytes changed", changed, e->nph);
		e->stale = 0; n_tex_changed++;
		uint64_t tu0 = us_now(); upload_texture(e, t); tex_account(e); t_texup += us_now() - tu0;
		if (hitch_log() && us_now() - tu0 > 1000) fprintf(stderr, "    gpu hitch: texture %#x fmt %#x %ux%u layout %d re-uploaded (%s) in %.2f ms\n", t->data, t->format, t->width, t->height, e->layout, e->bc ? "BC blocks" : "decoded", (us_now() - tu0) / 1e3);
		tex_budget_trim();   /* Senran v86 */
		return e;
	}
	if (e) {   /* same slot, another layout or extent: re-decode in place */
		if (trace_sync()) fprintf(stderr, "gpu trace: texture %#x fmt %#x %ux%u u%#x re-uploaded: its layout or extent changed\n", t->data, t->format, t->width, t->height, t->u_mode);
		if (e->layout != layout && e->tex) { batch_retire(e->tex, "texture released"); SDL_ReleaseGPUTexture(gpu(), e->tex); e->tex = 0; }   /* a different layout needs a different texture object */
		free(e->ph); e->ph = 0; e->stale = 0; n_tex_changed++;
	}
	TexEntry *moved = 0; uint64_t ch = 0;
	if (!e) {
		if (!t->width || !t->height) return 0;
		/* a texture whose bytes moved: Killzone compacts its streaming pool with sceGxmTransferCopy every frame (a 2 MB
		 * block 43,712 bytes down), so a dozen BC textures a frame came back at new addresses with the same bytes and were
		 * decoded and uploaded again as new. An entry holding exactly these bytes -- format, size, layout, mip count, span
		 * and a hash of the whole span, as uploaded -- takes the new address instead: its GPU texture is already right. */
		ch = hash_bytes(G(t->data), span); int lv = layout == 3 ? gfx_texture_cube_levels(t) : gfx_texture_levels(t);
		for (int i = 1; i < ntextures && !moved; i++) { TexEntry *x = &textures[i];
			if (x->tex && x->chash == ch && x->span == span && x->format == t->format && x->width == t->width && x->height == t->height && x->palette == t->palette && x->layout == layout && x->levels == lv) moved = x; }
		if (moved) {
			if (trace_sync()) fprintf(stderr, "gpu trace: texture %#x fmt %#x %ux%u u%#x: the same bytes as the one at %#x -- moved, not uploaded\n", t->data, t->format, t->width, t->height, t->u_mode, moved->addr);
			e = moved; free(e->ph); e->ph = 0; e->addr = t->data; e->stale = 0; n_tex_moved++;
		}
	}
	if (!e) {
		if (ntextures < MAXTEX && (tex_bytes <= tex_budget() || ntextures < 3)) e = &textures[ntextures++];
		else {   /* full (MAXTEX, or the byte budget): the least recently used goes, with its GPU objects (textures[0] is the unbound-unit fallback: kept) */
			e = &textures[1];
			for (int i = 2; i < ntextures; i++) if (textures[i].used < e->used) e = &textures[i];
			if (e->checked_frame == gpu_frame_no + 1) {   /* this frame's own textures don't fit: it thrashes again */
				static int said; if (!said++) fprintf(stderr, "    gpu: the texture cache (%d entries, %llu MB) can't hold one frame's textures: re-uploads every frame from here (RECOMP_GPU_TEX_BUDGET_MB)\n", ntextures, (unsigned long long)(tex_bytes >> 20));
			}
			tex_bytes -= e->bytes; pack_release(e);
			batch_retire(e->tex, "texture released");   /* its samplers go too: they are only bound with it */
			if (e->tex) SDL_ReleaseGPUTexture(gpu(), e->tex);
			for (int a = 0; a < 4; a++) for (int b = 0; b < 2; b++) for (int c = 0; c < 3; c++) for (int d = 0; d < 3; d++) if (e->samp[a][b][c][d]) SDL_ReleaseGPUSampler(gpu(), e->samp[a][b][c][d]);
			free(e->ph);
			/* Senran v40: evicting one entry per new texture let the cache settle
			 * above budget (admission checked before the big texture was added;
			 * RSS 2.8 GB in a 15-min v39 session). Keep evicting LRU entries not
			 * touched this frame until comfortably under budget. The freed slots
			 * stay as empty entries (tex 0, bytes 0) and are reused by LRU order. */
			tex_evict_to_budget(e, 0);
		}
		if (trace_sync()) fprintf(stderr, "gpu trace: texture %#x fmt %#x %ux%u u%#x uploaded: new\n", t->data, t->format, t->width, t->height, t->u_mode);
		memset(e, 0, sizeof *e); e->addr = t->data; e->format = t->format; e->width = t->width; e->height = t->height; e->palette = t->palette; n_tex_new++;
	}
	tex_index_store(tex_index, key, (uint16_t)(e - textures + 1), tex_index_4way());
	e->span = span; e->nph = tex_pages(t->data, span); e->ph = calloc(e->nph ? e->nph : 1, sizeof *e->ph);
	if (!e->ph) { oom_log("texture page hashes", (size_t)(e->nph ? e->nph : 1) * sizeof *e->ph); e->nph = 0; }   /* Senran v36: no hashes, rehash is a no-op */
	e->hot = e->streak = e->calm = e->full = 0; e->big_frame = 0;
	if (watch) e->wclock = gwatch_protect(e->addr, span);   /* before the bytes are hashed and decoded */
	{ uint32_t none = 0; tex_rehash(e, 1, 0, 0, &none); }
	e->checked_frame = gpu_frame_no + 1; e->used = ++tex_clock;
	t_texhash += us_now() - th0;
	if (moved && hash_bytes(G(t->data), span) == ch) return e;   /* (still those bytes now the pages are closed: a write in between uploads as usual) */
	{ uint64_t tu0 = us_now(); upload_texture(e, t); tex_account(e); t_texup += us_now() - tu0;
	  if (hitch_log() && us_now() - tu0 > 1000) fprintf(stderr, "    gpu hitch: texture %#x fmt %#x %ux%u layout %d uploaded new (%s) in %.2f ms\n", t->data, t->format, t->width, t->height, e->layout, e->bc ? "BC blocks" : "decoded", (us_now() - tu0) / 1e3); }
	tex_budget_trim();   /* Senran v86 */
	return e;
}

/* ---------------------------------------------------------------- render targets */
typedef struct {
	uint32_t addr, width, height, stride, format;
	uint8_t type;    /* SceGxmColorSurfaceType (GfxTarget.type): the layout guest memory holds this surface in -- the download/upload encoders must use it (Unit 13's G-buffer is tiled; written linearly, the ambient pass read 32x32 blocks of garbage) */
	SDL_GPUTexture *color, *depth;
	SDL_GPUTexture *own_depth;    /* the depth texture get_target made for it, if any -- `depth` is usually the depth table's (a scene binds its surface's: gfx_gpu_begin_scene), which this entry must never release */
	SDL_GPUTexture *fetch_copy;   /* a copy of `color` taken before a FRAGCOLOR draw, for that draw to sample (made on first need) */
	SDL_GPUTexture *lo;           /* render scale > 1: the 1x copy guest-memory syncs go through (made on first need) */
	SDL_GPUTexture *snap;         /* its pixels as its current scene began, copied on the GPU (target_snapshot; made on first need) */
	uint64_t snap_gen;            /* which snapshot that is (a view of it is rebuilt for the next) */
	int sampled;                  /* a GPU draw has read it as a texture (target_view): not a CPU readback buffer (see readback_enqueue) */
	int self_read;                /* a draw of a scene on it sampled the region it was drawing (same_region_read): its scenes start with a download */
	int cpu_reads;                /* the game read its guest memory on the CPU (the read watch, see readback_enqueue): read back after every scene */
	uint32_t arm_clock; uint64_t arm_gen;   /* the page write clock when its pages were last read-armed, and its gen then (target_download_to_guest) */
	uint64_t drawn_frame, prev_drawn_frame;   /* the last two frames (gpu_frame_no) a scene drew into it: drawn every frame, or now and then (skip_lossless) */
	int alias_in;                 /* this scene began with another target's bytes handed over (target_alias_sync): not its own last frame (skip_lossless) */
	int cpu_dirty;   /* guest memory was written since the GPU texture was last uploaded (a CPU-fallback draw happened) */
	int gpu_dirty;   /* the GPU texture has content guest memory doesn't (a GPU draw happened since the last download) */
	uint64_t used;   /* last use, for eviction */
	int kind;        /* target_kind: the GPU texture's format family */
	uint64_t gen;    /* write_clock when the GPU texture last got new content (a draw, an upload from guest) */
	uint8_t sx, sy;  /* its scale across and down in quarter units (0.5x = 2, 0.75x = 3, 1x = 4, 1.5x = 6): the render scale, or a boosted target's (target_scale) */
	uint64_t rows_gen; uint32_t rows_y0, rows_y1;   /* target_download_rows: the rows last brought down alone and the gen they were of (still gpu_dirty) */
	SDL_GPUTexture *mv; uint64_t mv_frame; uint32_t mv_n;   /* the motion target beside it (RECOMP_MV: mv_target), the frame it was
	                                                          * last cleared in (mv_qframe + 1) and its motion draws that frame */
} TargetEntry;
/* the GPU format a guest colour format renders into, with enough precision that a download encodes
 * the bits gfx_soft.c's target_write would: 8-bit families as RGBA8, the half-float families (F16,
 * U2F10F10F10, F11F11F10, SE5M9M9M9) as RGBA16F, F32/F32F32 as RGBA32F */
/* TK_U8S: an sRGB U8U8U8U8 colour surface (gfx.h GFX_TGT_GAMMA) -- an sRGB GPU texture, so the
 * shader's linear output is encoded on write and blending happens in linear, as on the hardware;
 * its bytes are the guest's bytes (the round trip is raw). Sampled directly the GPU decodes it, so a
 * non-gamma texture over it gets the shader's re-encode (UsseDrawUniforms.tex_srgb word 1). */
/* TK_HDR10 (opt-in, RECOMP_GPU_HDR_RG11B10=1): a U2F10F10F10 target as R11G11B10_UFLOAT, 4 bytes a
 * texel as on the Vita, instead of RGBA16F's 8. Its alpha reads as 1.0 everywhere (the view decode's
 * 2-bit alpha, a FRAGCOLOR fetch, a DST_ALPHA blend factor), where RGBA16F kept what the shader wrote;
 * HDR values differ by the 11/11/10-bit encoding before the view's own f10 quantisation. An A/B of
 * the lighting passes' bandwidth, off by default until that difference is measured as harmless. (The
 * translator sees it as its own colour kind: a raw-word colour program would lay its words out as
 * bytes there, as it would for RGBA8 -- no program writes raw words into an HDR target.) */
enum { TK_U8, TK_F16, TK_F32, TK_U8S, TK_HDR10, TK_F16RAW = USSE_COLOR_KIND_F16_RAW };
/* The F32 family (F32: one word a pixel, F32F32: two; the Vita has no wider float colour format)
 * renders as R32G32_FLOAT, 8 bytes a texel, not RGBA32F's 16: gfx_soft.c's target_write stores
 * exactly words 0 and 1 of the colour and its decode reads back (r, g, 0, 1), which is what an R32G32
 * texture samples as -- nothing downstream ever read channels b/a (the byte views pick word 0 or 1,
 * the translator's raw-word layout puts word k in channel k and the GPU drops k >= 2, the download
 * encodes two words). Unit 13's F32F32 G-buffer at 16 B/px was twice the write and twice the read of
 * its ~60 light volumes a frame, at every render scale. RECOMP_GPU_F32F32_RGBA=1: RGBA32F as before,
 * also the fallback where R32G32 is no render target format. Decided once, before the first target. */
static int f32_rg(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("RECOMP_GPU_F32F32_RGBA");
		if (!gpu()) return 0;   /* (no device yet: nothing is created from the answer) */
		v = !(e && *e && *e != '0') && SDL_GPUTextureSupportsFormat(gpu(), SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
	}
	return v;
}
static int hdr_rg11b10(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("RECOMP_GPU_HDR_RG11B10"); int want = e && *e && *e != '0';
		if (!gpu()) return 0;
		v = want && SDL_GPUTextureSupportsFormat(gpu(), SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
		if (want && !v) fprintf(stderr, "gpu: R11G11B10_UFLOAT is no render target format here: U2F10F10F10 targets stay RGBA16F\n");
	}
	return v;
}
static int target_kind(uint32_t fmt) {
	switch (fmt & 0xF1800000u) {
	case 0x41000000u: return hdr_rg11b10() ? TK_HDR10 : TK_F16;
	case 0x01000000u: case 0x00800000u: case 0xF0000000u: case 0x21000000u: case 0x31000000u: return TK_F16;
	case 0x10800000u: case 0x11000000u: return TK_F32;
	default: return GFX_TGT_GAMMA(fmt) && (fmt & 0xF1800000u) == 0 ? TK_U8S : TK_U8;
	}
}
static SDL_GPUTextureFormat kind_format(int k) {
	return k == TK_F32 ? (f32_rg() ? SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT : SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT) : k == TK_F16 ? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT
	     : k == TK_F16RAW ? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM
	     : k == TK_HDR10 ? SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT : k == TK_U8S ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
}
static uint32_t kind_bytes(int k) { return k == TK_F32 ? (f32_rg() ? 8u : 16u) : k == TK_F16 || k == TK_F16RAW ? 8 : 4; }   /* (TK_HDR10: 4) */
static int target_kind_matches(int logical, int stored) { return logical == stored || (logical == TK_F16 && stored == TK_F16RAW); }
/* ---- internal resolution. RECOMP_RENDER_SCALE=n (0.5, 0.75, 1, 1.5, 2, ... 6;
 * F2 in the window cycles the same picks): every GPU render target, depth/stencil
 * surface, view and FRAGCOLOR copy is n times its guest surface's size, and every draw's viewport
 * and scissor n times its own -- the game's geometry is rasterised at n times the Vita's resolution
 * (picks 1/1.5/2/2.5/3/4/5/6x; 6x = 5760x3264 for the 960x544 frame. A saved
 * 0.5x/0.75x main scale migrates to 1x -- sub-1x is the separate Render 3D
 * layer, sub3d.h. Maksimal still forces 2x from the launcher, unchanged).
 * TargetEntry and DepthEntry keep the guest's sizes (the syncs, views and address lookups all work
 * in guest pixels); RSX()/RSY() are the GPU texture's. Guest memory stays 1x: a download
 * point-samples each pixel's block down through a 1x copy (TargetEntry.lo), an upload replicates
 * each pixel up the same way (below 1x, which only a boosted/factor-0 target
 * rule can still produce, the same 1x copy is the bridge, blitted down/up).
 * Textures from guest memory are unchanged (sampled at the finer/coarser rate,
 * they pick finer/coarser mip levels). RECOMP_GFX_CHECK compares per guest pixel: 1x.
 * Scales are stored in QUARTER units (render_scale.h: 0.5x = 2, 0.75x = 3, 1x = 4, 1.5x = 6,
 * 2x = 8, ... 6x = 24) -- rscale, rscale_x, scene_sx/sy, Target/Tex/DepthEntry sx/sy, the
 * batch's gsx/gsy, snap_fetch's word 3 -- so 0.75x is exact integer arithmetic and every scale
 * the old half units could name is bit-identical (scaled_dim/scaled_coord double both sides). */
static int rscale = RSCALE_Q_1, rscale_req;   /* quarter units (above); rscale_req 0 = no request */
#define RSCALE_MAX RSCALE_Q_MAX   /* quarter units: 6x = 5760x3264 for a 960x544 frame */
int gfx_gpu_render_scale_max(void) { return RSCALE_MAX; }   /* quarter units */
static uint32_t scaled_dim(uint32_t v, int q) { return rscale_dim(v, q); }
static int scaled_coord(int v, int q) { return rscale_coord(v, q); }
static float scale_f(int q) { return rscale_f(q); }
/* and horizontally: for a wider aspect ratio (window.c window_aspect_widen: the game's camera hook draws a
 * k-times wider view into the same guest frame) stock nativ-SP makes the x scale rscale * k rounded up, so
 * the extra view gets its own pixels instead of being squeezed -- at render scale 1 on a 2400x1080 phone
 * (k 1.259) that silently doubles every target to 1920x544, twice the fragment work the player picked.
 * Senran v12 caps it anamorphically at the chosen render scale (rscale_x <= rscale, want_rscale_x): the
 * frame stays 960x544 at scale 1 (480x272 at 0.5x, 720x408 at 0.75x), present stretches it to the
 * window, the view is k times wider with the vertical untouched and the HUD narrowed 1/k
 * (hud_layout) -- the same pixel count as the native aspect at that scale, at every scale, no crop
 * and no squash. RECOMP_ASPECT_XCAP=0 restores the stock rounded-up width. Every target,
 * depth surface, view, viewport, scissor and copy below is RSX wide and RSY high; the texel-addressed
 * shader paths (target views, snap_fetch) take both factors. 1 and rscale at the native aspect either way. */
static int rscale_x = RSCALE_Q_1;   /* quarter units */
#define RSX(v) scaled_dim((uint32_t)(v), rscale_x)
#define RSY(v) scaled_dim((uint32_t)(v), rscale)
/* above 1x only: snap_fetch/sprite-clamp/warm-up semantics were proven
 * there; at 0.5x/0.75x they stay off exactly as at 1x */
#define SCALED (rscale > RSCALE_Q_1 || rscale_x > RSCALE_Q_1)
/* ---- a target's own resolution (RECOMP_TARGET_SCALE, a game's RUN_ENV: "<w>x<h>:<factor>[,...]"): a render target of that
 * guest size draws at <factor> times the render scale, rounded to whole texels a guest pixel -- a game that renders its
 * world below the screen's resolution (Uncharted: 720x408, composited onto its 960x544 frame) gets the world at the
 * screen's texel density instead of three quarters of it. Every texel-addressed path takes the owner's scale (TargetEntry,
 * DepthEntry and view TexEntry sx, sy): the target's texture, its scenes' viewport, scissor, framebuffer copy and depth
 * surface, its views, uploads, downloads and readbacks, snap_fetch's block, the visibility counts' divisor.
 * UC-LAMP: <factor> 0 keeps that size at the game's own resolution whatever the render scale (only a wider aspect still
 * widens it) -- a post-effect chain whose shaders step one guest texel at a time (Uncharted's 360x204 / 180x102 glow:
 * a 2x2 downsample's four taps one guest texel apart caught a quarter of each 4x4 block at render scale 4, and the
 * lamps' glow came out as a grid of squares; Vita3K, at the game's resolution, draws it smooth). */
static TargetScaleRule tscale[TARGET_SCALE_RULES]; static int ntscale = -1;   /* (target_scale.h: the rules and their tests) */
static void tscale_init(void) { if (ntscale < 0) ntscale = target_scale_parse(getenv("RECOMP_TARGET_SCALE"), tscale); }
int gfx_gpu_target_scale_supported(void) { tscale_init(); return ntscale > 0; }   /* the game names targets to draw finer (the overlay's "Full-resolution world" row) */
static void target_scale(uint32_t w, uint32_t h, uint8_t *sx, uint8_t *sy) {
	tscale_init();
	/* (settings "full_res_world" 0: the game's own resolution for the finer rules; read at each scene: a change applies at
	 * once -- targets at the other scale are new entries, the old ones age out; a factor-0 rule holds either way) */
	int k = target_scale_of(tscale, ntscale, w, h, rscale, rscale_x, ntscale > 0 && settings_int("full_res_world", 1), sx, sy);
	static uint8_t said[TARGET_SCALE_RULES];
	if (k >= 0 && tscale[k].f == 0.0f && !said[k]) { said[k] = 1; fprintf(stderr, "    gpu: target %ux%u at the game's resolution (RECOMP_TARGET_SCALE %ux%u:0; render scale %gx)\n", w, h, w, h, scale_f(rscale)); }
}
static int any_scaled(void) { tscale_init(); return SCALED || ntscale > 0; }
#define TSX(e, v) scaled_dim((uint32_t)(v), (e)->sx)
#define TSY(e, v) scaled_dim((uint32_t)(v), (e)->sy)
/* != 1x: the guest-memory sync bridge (target_lo) is needed below 1x too */
#define TSCALED(e) ((e)->sx != RSCALE_Q_1 || (e)->sy != RSCALE_Q_1)
static int scene_sx = RSCALE_Q_1, scene_sy = RSCALE_Q_1;   /* the current scene's target's scale, quarter units (gfx_gpu_begin_scene) */
float window_aspect_widen(void);   /* window.c (gfxreplay.c: 1, replays render at the captured aspect) */
static int want_rscale_x(int n) {   /* n and the result in quarter units (render_scale.h) */
	static int xcap = -1; if (xcap < 0) { const char *e = getenv("RECOMP_ASPECT_XCAP"); xcap = !(e && *e && *e == '0'); }   /* anamorphic cap (above): widening never raises the width past the render scale the player chose; =0 is stock */
	return rscale_want_x(n, window_aspect_widen(), xcap);
}
/* RECOMP_GPU_PRESENT_NOSYNC=1 (headless measurement): a presented frame is NOT downloaded to guest memory
 * at present when nothing reads it there. With a window the frame goes to the swapchain from its GPU
 * texture and guest memory keeps the frame before it (gfx_gpu_present); headless, nothing shows the
 * frame, and the download (a fence wait on the whole frame's GPU work, then a float decode and encode
 * of 960x544 pixels) is 8-12 ms of renderer time a frame the windowed game never pays -- a headless
 * frame-time measurement with it on isn't the game the player plays. Shot frames still sync (RECOMP_SHOT
 * reads guest memory), as do CPU reads and writes of the frame (gfx_gpu_guest_writing, target_view). */
/* A FRAGCOLOR draw's framebuffer copy as a blit (a render pass), not vkCmdCopyImage, on Vulkan. With the copy, Killzone
 * windowed at 3x and 21:9 (3840x1632 targets) lost the device as its level loaded, about one run in two with mailbox
 * presentation and now and then with vsync: the RTX laptop's driver (617.42) reported an invalid write inside another
 * 64 MB image while that copy ran (VK_LAYER_LUNARG_crash_diagnostic, 3 of 3 dumps), with validation and sync validation
 * clean. As a blit: 0 losses in 17 runs, and byte-identical frames (frame_4739 replayed at 3x, 2026-10-26). Metal keeps
 * the copy. RECOMP_GPU_FETCH_BLIT=0|1 picks. */
static int fetch_blit(void) {
	static int v = -1;
	if (v < 0) { const char *e = getenv("RECOMP_GPU_FETCH_BLIT"), *dv = gpu() ? SDL_GetGPUDeviceDriver(gpu()) : 0; v = e && *e ? *e != '0' : dv && !strcmp(dv, "vulkan"); }
	return v;
}
static int present_nosync(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_GPU_PRESENT_NOSYNC"); v = !(e && *e && *e == '0'); } return v; }   /* headless present default: lazy (2026-11-07); =0 restores the eager guest-memory present */
static int scale_quantize(float f) {   /* a scale as written ("1.5", "2", "6") to quarter units, clamped 1x..6x (saved 0.5/0.75 -> 1x) */
	return rscale_quantize(f);
}
static void render_scale_log(const char *what) {
	/* proof line: the active size itself, at every scale incl. 1x */
	fprintf(stderr, "gpu: render scale %gx (%ux%u for a 960x544 frame, %gx horizontally)%s\n",
	        scale_f(rscale), scaled_dim(960, rscale_x), scaled_dim(544, rscale), scale_f(rscale_x), what);
}
static void render_scale_init(void) {
	static int done; if (done) return; done = 1;
	const char *e = getenv("RECOMP_RENDER_SCALE");
	/* the environment over the game's settings.ini; the setting is a float (1/1.5/2/2.5/3/4/5/6), old integer values parse as themselves; default 1x unchanged */
	const float written = e && *e ? (float)atof(e) : (float)settings_float("render_scale", 1.0);
	int n = scale_quantize(written);
	/* a saved sub-1x (0.5/0.75, removed) or over-6x value migrates durably, not
	 * just in memory -- but only when the saved value is the source: an env
	 * override (Maksimal forcing 2x over a saved 6x) never rewrites the save */
	if ((!e || !*e) && settings_has("render_scale") && (!(written >= 1.0f) || written > 6.0f)) {
		fprintf(stderr, "    gpu: saved render_scale %g migrated to %gx (main resolution is 1x..6x)\n", written, scale_f(n));
		settings_set_float("render_scale", scale_f(n)); settings_save();
	}
	if (getenv("RECOMP_GFX_CHECK")) n = RSCALE_Q_1;
	rscale = n; rscale_x = want_rscale_x(n); metrics_set_render_scale(scale_f(n));
	render_scale_log("");   /* always: the log must prove the active size, 1x included */
}
/* F2 (window.c): 1 -> 1.5 -> 2 -> 2.5 -> 3 -> 4 -> 5 -> 6 -> 1, next scene */
void gfx_gpu_render_scale_cycle(void) {
	int cur = __atomic_load_n(&rscale_req, __ATOMIC_RELAXED); if (!cur) cur = rscale;
	__atomic_store_n(&rscale_req, rscale_next(cur), __ATOMIC_RELAXED);
}
/* the overlay menu's Display page: a direct pick instead of cycling, same clamp and timing as F2 (quarter units) */
void gfx_gpu_render_scale_request(int n) {
	if (n < RSCALE_Q_1) n = RSCALE_Q_1; if (n > RSCALE_MAX) n = RSCALE_MAX;
	__atomic_store_n(&rscale_req, n, __ATOMIC_RELAXED);
}
int gfx_gpu_render_scale(void) { return __atomic_load_n(&rscale, __ATOMIC_RELAXED); }   /* quarter units: 4 = 1x, 6 = 1.5x, 8 = 2x, 24 = 6x (read from the present thread too) */
int gfx_gpu_render_scale_wanted(void) { const int r = __atomic_load_n(&rscale_req, __ATOMIC_RELAXED); return r ? r : rscale; }   /* (the menus' pick: a request waits for the next scene, and the game is paused under the menu) */
/* Allocation safety for manual >2x: a failed frame-sized surface (main
 * colour/depth, snapshot, FRAGCOLOR copy, view, depth preload, present slot,
 * post FXAA/framegen-blend texture) must not crash, black-screen, or retry
 * the same huge allocation every scene/present. Step DOWN one pick at the
 * next scene (6 -> 5 -> 4 -> 3 -> 2.5 -> 2, rscale_step_down; apply_render_scale
 * persists the stepped value, so the next launch starts there too) and keep
 * stepping if the lower pick also fails, floored at 2x (Maksimal's proven
 * ceiling: at/below 2x a failure is not a resolution problem and the
 * existing software/no-depth/plain-blit guards own it). The failing scene
 * itself uses those same guards (software scene, no depth, guest-memory
 * snapshot, plain present blit, previous frame held). A request already
 * queued for a different scale (an earlier failure this scene, or the
 * player's own pick) is left alone -- it applies at the next scene and any
 * failure there steps down from that scale. Re-picking a higher scale later
 * and failing again steps down again: there is no once-per-process latch. */
static void rscale_alloc_failed(const char *what, uint32_t w, uint32_t h) {
	const int cur = __atomic_load_n(&rscale, __ATOMIC_RELAXED);
	if (cur <= RSCALE_Q_2) return;
	const int pending = __atomic_load_n(&rscale_req, __ATOMIC_RELAXED);
	if (pending && pending != cur) return;   /* already stepping/picked: next scene decides */
	const int down = rscale_step_down(cur);
	fprintf(stderr, "    gpu: resolution %gx allocation failed (%s %ux%u: %s); stepping down to %gx next scene\n",
	        scale_f(cur), what, w, h, SDL_GetError(), scale_f(down));
	__atomic_store_n(&rscale_req, down, __ATOMIC_RELAXED);
}
/* window.c present slots + post.c frame-sized textures report through here */
void gfx_gpu_render_scale_alloc_failed(const char *what, uint32_t w, uint32_t h) { rscale_alloc_failed(what, w, h); }
static uint16_t f2h(float f) {   /* round-to-nearest-even half, with the specials */
	uint32_t b; memcpy(&b, &f, 4);
	uint32_t s = (b >> 16) & 0x8000, e = (b >> 23) & 0xff, m = b & 0x7fffff;
	if (e == 0xff) return (uint16_t)(s | 0x7c00 | (m ? 0x200 : 0));
	int ne = (int)e - 127 + 15;
	if (ne >= 31) return (uint16_t)(s | 0x7c00);
	if (ne <= 0) { if (ne < -10) return (uint16_t)s; m |= 0x800000; uint32_t sh = (uint32_t)(14 - ne); uint32_t h = m >> sh, rem = m & ((1u << sh) - 1), half = 1u << (sh - 1); if (rem > half || (rem == half && (h & 1))) h++; return (uint16_t)(s | h); }
	uint32_t h = s | (uint32_t)ne << 10 | (m >> 13), rem = m & 0x1fff;
	if (rem > 0x1000 || (rem == 0x1000 && (h & 1))) h++;
	return (uint16_t)h;
}
static float h2f(uint16_t h) {
	uint32_t s = (uint32_t)(h & 0x8000) << 16, e = (h >> 10) & 31, m = h & 0x3ff, b;
	if (e == 0) { if (!m) b = s; else { int sh = 0; while (!(m & 0x400)) { m <<= 1; sh++; } b = s | (uint32_t)(113 - sh) << 23 | (m & 0x3ff) << 13; } }
	else if (e == 31) b = s | 0x7f800000 | m << 13;
	else b = s | (e + 112) << 23 | m << 13;
	float f; memcpy(&f, &b, 4); return f;
}
/* a deferred renderer (Unit 13: G-buffer, HDR, shadow, UI passes) cycles through many surfaces;
 * when full, the least recently used one is synced back to guest memory and released */
#define MAXTARGET 32
static TargetEntry targets[MAXTARGET]; static int ntargets;
static uint64_t target_clock;
static void target_download_to_guest(TargetEntry *e);
static uint32_t n_fallback, n_gpu_draws; static uint64_t n_gpu_indices;   /* n_gpu_indices: this frame's GPU draws' index counts summed (RECOMP_GPU_STATS: how much geometry -- a level of detail setting's effect) */
/* metrics.c: how many draws this run has sent to the GPU vs. the software fallback path, so far --
 * cumulative, read-only; metrics.c takes its own deltas (RECOMP_GPU_STATS's report, above, is the
 * only thing that ever zeroes these, once a second while it's on) */
void gfx_gpu_get_counts(uint32_t *gpu_draws, uint32_t *fallback_draws) {   /* another thread reads them: atomic both ways */
	*gpu_draws = __atomic_load_n(&n_gpu_draws, __ATOMIC_RELAXED); *fallback_draws = __atomic_load_n(&n_fallback, __ATOMIC_RELAXED);
}
/* RECOMP_GPU_TRACE_SYNC=1: every target upload/download, depth preload, software fallback and sampler binding on stderr */
static int trace_sync(void) {   /* RECOMP_GPU_TRACE_SYNC=1: every sync, flush and view; =a-b: only while gpu_frame_no (presents) is in a..b */
	static int v = -1; static uint64_t lo, hi = ~0ull;
	if (v < 0) { const char *e = getenv("RECOMP_GPU_TRACE_SYNC"); v = e != 0; if (e && strchr(e, '-')) { lo = strtoull(e, 0, 10); hi = strtoull(strchr(e, '-') + 1, 0, 10); } }
	return v && gpu_frame_no >= lo && gpu_frame_no <= hi;
}
static uint32_t trace_addr(void) {
	static uint32_t a = 0xffffffffu;
	if (a == 0xffffffffu) { const char *e = getenv("RECOMP_GPU_TRACE_ADDR"); a = e ? (uint32_t)strtoul(e, 0, 16) : 0; }
	return a;
}
/* its GPU objects. Only the depth texture it made itself: `depth` may be a texture the depth table
 * owns -- or owned, and has since released (a surface evicted from the table while a target still
 * pointed at it). Asking the table whether it is "shared" released such a texture a second time
 * whenever the table had already let it go: an F2 render scale change, which drops the table before
 * the depth-only scratch target, aborted in SDL's pending-destroy list (pointer being freed was not
 * allocated) */
static void target_release(TargetEntry *e) {
	if (e->color) SDL_ReleaseGPUTexture(gpu(), e->color);
	if (e->fetch_copy) SDL_ReleaseGPUTexture(gpu(), e->fetch_copy);
	if (e->lo) SDL_ReleaseGPUTexture(gpu(), e->lo);
	if (e->snap) SDL_ReleaseGPUTexture(gpu(), e->snap);
	if (e->own_depth) SDL_ReleaseGPUTexture(gpu(), e->own_depth);
	if (e->mv) SDL_ReleaseGPUTexture(gpu(), e->mv);
	e->color = e->fetch_copy = e->lo = e->snap = e->depth = e->own_depth = e->mv = 0;
}
/* FSR upscaling (M4, RECOMP_FSR_RENDER=<n> below the render scale): the main target -- by its address and size, last
 * frame's -- is drawn at that internal scale; FSR writes the frame at the render scale into the same address's entry at
 * that scale, which, the newest over the address, is what everything after it samples (target_view) */
static struct { uint32_t addr, w, h; } fsr_lo; static int fsr_forward = 1;   /* (fsr_forward: last frame's lit image was the main target -- a deferred renderer doesn't upscale: its G-buffer would shrink under its full-size lighting) */
static int fsr_render_scale(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_FSR_RENDER"); v = e ? atoi(e) : 0; if (v < 0) v = 0; } return v; }
static int fsr_on(void);
static int fsr_upscaling(void) { return fsr_on() && fsr_forward && fsr_render_scale() > 0 && !(rscale % 4) && fsr_render_scale() * 4 < rscale; }   /* FSR's internal scale is an integer: integer render scale only, no FSR at/below it */
static void fsr_lo_scale(uint8_t *sx, uint8_t *sy) {   /* the internal scale, its across in proportion to the render scale's (a widened aspect's rscale_x); quarter units out */
	const int i = fsr_render_scale(), x = (rscale_x * i * 4 + rscale / 2) / rscale;
	*sx = (uint8_t)(x < 4 ? 4 : x); *sy = (uint8_t)(i * 4);   /* quarter units: FSR internal 1x = 4 (was half-unit i*2, half the intended height) */
}
static TargetEntry *get_target_at(const GfxTarget *t, uint8_t sx, uint8_t sy);
static TargetEntry *get_target(const GfxTarget *t) {
	uint8_t sx, sy; target_scale(t->width, t->height, &sx, &sy);
	if (fsr_upscaling() && t->data == fsr_lo.addr && t->stride == fsr_lo.w && t->height == fsr_lo.h) fsr_lo_scale(&sx, &sy);
	return get_target_at(t, sx, sy);
}
static TargetEntry *get_target_at(const GfxTarget *t, uint8_t sx, uint8_t sy) {
	for (int i = 0; i < ntargets; i++) if (targets[i].addr == t->data && targets[i].width == t->stride && targets[i].height == t->height && target_kind_matches(target_kind(t->format), targets[i].kind) && targets[i].type == t->type && targets[i].sx == sx && targets[i].sy == sy) {
		TargetEntry *e = &targets[i];
		e->used = ++target_clock;
		if (!e->color) { bind_serial++;   /* v91 structural change */
			/* Senran v75: colour released by the idle sweep -- recreate it; guest memory holds the pixels (downloaded before release), so cpu_dirty re-uploads on first sync */
			SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = kind_format(e->kind),
				.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
				.width = TSX(e, e->width), .height = TSY(e, e->height), .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
			e->color = SDL_CreateGPUTexture(gpu(), &tci);
			if (!e->color) { rscale_alloc_failed("colour target recreate", TSX(e, e->width), TSY(e, e->height)); fprintf(stderr, "    gpu: render target %#x %ux%u recreate after idle release: %s\n", e->addr, e->width, e->height, SDL_GetError()); return 0; }
			e->cpu_dirty = 1; e->gpu_dirty = 0;
		}
		/* the same colour address can be used by one scene with a depth buffer and another
		 * without (e.g. a 3D world pass vs. a flat composite/UI pass onto the same surface) --
		 * a pipeline built for the depth case needs an actual depth attachment to hand the render
		 * pass, even if this target's very first use here didn't have one yet */
		if (t->depth && !e->own_depth) {
			SDL_GPUTextureCreateInfo dci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = depth_format(), .usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,   /* SAMPLER: vc217 particle 0.5x conservative depth downsample reads it */
				.width = TSX(e, e->width), .height = TSY(e, e->height), .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
			e->depth = e->own_depth = SDL_CreateGPUTexture(gpu(), &dci);
			if (!e->depth) { rscale_alloc_failed("depth target", TSX(e, e->width), TSY(e, e->height)); e->cpu_dirty = 1; return 0; }
		}
		return e;
	}
	TargetEntry *e;
	if (ntargets < MAXTARGET) e = &targets[ntargets++];
	else {
		e = &targets[0];
		for (int i = 1; i < MAXTARGET; i++) if (targets[i].used < e->used) e = &targets[i];
		if (e->gpu_dirty) target_download_to_guest(e);   /* its pixels live on in guest memory */
		target_release(e);
	}
	bind_serial++;   /* v91: target entry created/repurposed */
	memset(e, 0, sizeof *e); e->addr = t->data; e->width = t->stride; e->height = t->height; e->format = t->format; e->type = t->type; e->used = ++target_clock; e->sx = sx; e->sy = sy;
	e->kind = target_kind(t->format);
	e->cpu_dirty = 1; e->gen = ++write_clock;   /* starts as whatever guest memory holds (an earlier frame's render, a CPU write) */
	SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = kind_format(e->kind),
		.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
		.width = TSX(e, e->width), .height = TSY(e, e->height), .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
	e->color = SDL_CreateGPUTexture(gpu(), &tci);
	if (t->depth) {
		SDL_GPUTextureCreateInfo dci = tci; dci.format = depth_format(); dci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;   /* SAMPLER: vc217 fx_half depth */
		e->depth = e->own_depth = SDL_CreateGPUTexture(gpu(), &dci);
	}
	if (!e->color || (t->depth && !e->depth)) {   /* the software path takes this scene instead */
		rscale_alloc_failed("colour/depth target", TSX(e, e->width), TSY(e, e->height));
		fprintf(stderr, "    gpu: render target %#x %ux%u fmt %#x: %s\n", t->data, e->width, e->height, t->format, SDL_GetError());
		target_release(e);
		memset(e, 0, sizeof *e);
		return 0;
	}
	return e;
}
/* guest memory -> the GPU colour texture (a CPU-fallback draw wrote guest memory; later GPU draws
 * in this scene need to see it) */
/* a TargetEntry as the GfxTarget gfx_soft.c's decode/encode need (only data/format/stride/height
 * matter to them; the GPU texture is always R8G8B8A8, so this entry's own "width" -- really its
 * stride, see get_target -- is both the GfxTarget stride and the decoded/encoded buffer's) */
static GfxTarget target_entry_as_gfx(const TargetEntry *e) { GfxTarget t = { e->addr, e->format, e->width, e->height, e->width, 0 }; t.type = e->type; return t; }

/* R11G11B10_UFLOAT's components: unsigned floats with a 5-bit exponent (bias 15) and 6 (R, G) or 5 (B)
 * mantissa bits -- gfx_soft.c's to_small_float/small_float rules (round half up, 65504 saturates,
 * nothing below zero), for the guest-memory round trip of a TK_HDR10 target */
#include <math.h>
static uint32_t to_ufloat(float f, int mbits) {
	if (!(f > 0)) return 0;
	if (f >= 65504.f) return (30u << mbits) | ((1u << mbits) - 1);
	int e; float m = frexpf(f, &e);   /* f = m * 2^e, m in [0.5, 1) */
	int be = e - 1 + 15;
	if (be <= 0) return (uint32_t)(f * ldexpf(1.f, 14 + mbits) + .5f) & ((1u << mbits) - 1);
	uint32_t mant = (uint32_t)((m * 2 - 1) * (1u << mbits) + .5f);
	if (mant >> mbits) { mant = 0; be++; }
	return ((uint32_t)be << mbits) | mant;
}
static float from_ufloat(uint32_t v, int mbits) {
	uint32_t e = v >> mbits, m = v & ((1u << mbits) - 1);
	if (e == 0) return ldexpf((float)m, -14 - mbits);
	if (e == 31) return m ? 0.f : 65504.f;
	return ldexpf(1.f + (float)m / (1u << mbits), (int)e - 15);
}
/* RGBA floats <-> the GPU texture's own texel bytes for its kind (kind_bytes each) */
static void floats_to_texels(int kind, const float *in, uint8_t *out, uint32_t n) {
	uint32_t tb = kind_bytes(kind);
	for (uint32_t i = 0; i < n; i++) {
		const float *c = in + 4 * i;
		if (kind == TK_F32) memcpy(out + tb * i, c, tb);   /* R32G32: the first two words; RGBA32F: all four */
		else if (kind == TK_F16 || kind == TK_F16RAW) { uint16_t h[4] = { f2h(c[0]), f2h(c[1]), f2h(c[2]), f2h(c[3]) }; memcpy(out + 8 * i, h, 8); }
		else if (kind == TK_HDR10) { uint32_t p = to_ufloat(c[0], 6) | to_ufloat(c[1], 6) << 11 | to_ufloat(c[2], 5) << 22; memcpy(out + 4 * i, &p, 4); }
		else for (int k = 0; k < 4; k++) { float v = c[k]; out[4 * i + k] = (uint8_t)(v <= 0 ? 0 : v >= 1 ? 255 : (uint32_t)(v * 255 + .5f)); }
	}
}
static void texels_to_floats(int kind, const uint8_t *in, float *out, uint32_t n) {
	uint32_t tb = kind_bytes(kind);
	for (uint32_t i = 0; i < n; i++) {
		float *c = out + 4 * i;
		if (kind == TK_F32) { memcpy(c, in + tb * i, tb); if (tb == 8) { c[2] = 0; c[3] = 1; } }   /* R32G32 samples as (r, g, 0, 1): gfx_soft.c's F32F32 decode */
		else if (kind == TK_F16 || kind == TK_F16RAW) { uint16_t h[4]; memcpy(h, in + 8 * i, 8); for (int k = 0; k < 4; k++) c[k] = h2f(h[k]); }
		else if (kind == TK_HDR10) { uint32_t p; memcpy(&p, in + 4 * i, 4); c[0] = from_ufloat(p & 0x7ff, 6); c[1] = from_ufloat((p >> 11) & 0x7ff, 6); c[2] = from_ufloat(p >> 22, 5); c[3] = 1; }
		else for (int k = 0; k < 4; k++) c[k] = in[4 * i + k] / 255.f;
	}
}
/* guest memory -> the GPU colour texture (a CPU-fallback draw wrote guest memory, or the target is
 * new and starts as whatever an earlier frame or the CPU left there) */
static TargetEntry *scene_entry;   /* the current scene's colour target (see gfx_gpu_begin_scene) */
static int scene_open;             /* between gfx_gpu_begin_scene and gfx_gpu_end_scene (scene_entry stays set after: the last scene's) */
static pthread_t scene_thread;      /* the thread that began it */
static int scene_trace_addr, scene_trace_draw;
static SDL_GPUTexture *target_lo(TargetEntry *e) {   /* render scale > 1: the 1x copy of e's texture guest-memory syncs go through */
	if (!e->lo) {
		SDL_GPUTextureCreateInfo ci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = kind_format(e->kind), .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
			.width = e->width, .height = e->height, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		e->lo = SDL_CreateGPUTexture(gpu(), &ci);
		if (!e->lo) fprintf(stderr, "    gpu: 1x copy of target %#x %ux%u: %s\n", e->addr, e->width, e->height, SDL_GetError());
	}
	return e->lo;
}
static void target_upload_from_guest(TargetEntry *e) {
	if (e == scene_entry || batch_uses(e->color)) batch_flush("target upload");   /* the upload's own command buffer would otherwise run before the pending draws (or view passes) it must follow */
	if (trace_sync()) fprintf(stderr, "gpu trace: upload target %#x from guest (after %u gpu + %u software draws)\n", e->addr, n_gpu_draws, n_fallback);
	uint32_t npx = e->width * e->height, n = kind_bytes(e->kind) * npx;
	float *f = 0; uint8_t *raw = malloc(n);
	if (!raw) { oom_log("target upload", n); return; }   /* Senran v36: cpu_dirty stays set, retried next sync */
	GfxTarget t = target_entry_as_gfx(e);
	if (e->kind == TK_F16RAW) gfx_decode_target_raw(&t, raw);
	else {
		f = malloc(16u * npx);
		if (!f) { oom_log("target upload floats", 16u * npx); free(raw); return; }
		gfx_decode_target_f32(&t, f);   /* the game's own declared colour format (565, F16, F32F32, ...), decoded as gfx_soft.c reads it */
		if (trace_sync() && npx > 10 * e->width + 10) fprintf(stderr, "gpu trace:   upload (10,10) = %g %g %g, guest word %#x\n", f[4 * (10 * e->width + 10)], f[4 * (10 * e->width + 10) + 1], f[4 * (10 * e->width + 10) + 2], RD32(e->addr + 4 * (10 * e->width + 10)));
		floats_to_texels(e->kind, f, raw, npx);
	}
	SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = n };
	SDL_GPUTransferBuffer *xb = SDL_CreateGPUTransferBuffer(gpu(), &xci);
	void *map = SDL_MapGPUTransferBuffer(gpu(), xb, true); memcpy(map, raw, n); SDL_UnmapGPUTransferBuffer(gpu(), xb);
	free(f); free(raw);
	SDL_GPUTexture *up = TSCALED(e) && target_lo(e) ? e->lo : e->color;   /* scaled: the 1x copy, then each pixel replicated up */
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu()); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTextureTransferInfo src = { .transfer_buffer = xb, .pixels_per_row = e->width, .rows_per_layer = e->height };
	SDL_GPUTextureRegion dst = { .texture = up, .w = e->width, .h = e->height, .d = 1 };
	SDL_UploadToGPUTexture(cp, &src, &dst, true);
	SDL_EndGPUCopyPass(cp);
	if (up != e->color) {
		SDL_GPUBlitInfo bl = { .source = { .texture = up, .w = e->width, .h = e->height }, .destination = { .texture = e->color, .w = TSX(e, e->width), .h = TSY(e, e->height) }, .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_NEAREST };
		SDL_BlitGPUTexture(cmd, &bl);
	}
	SDL_SubmitGPUCommandBuffer(cmd);
	SDL_ReleaseGPUTransferBuffer(gpu(), xb);
	e->cpu_dirty = 0; e->gen = ++write_clock;
}
/* the GPU colour texture -> RGBA floats in a caller-owned buffer (not guest memory: RECOMP_GFX_CHECK
 * compares it against the software path without the two stepping on each other) */
static void target_download_texels(TargetEntry *e, float *out, uint8_t *raw);
static void target_download_floats(TargetEntry *e, float *out) { target_download_texels(e, out, 0); }
static void target_download_texels(TargetEntry *e, float *out, uint8_t *raw) {   /* raw: the texture's bytes as they are (kind_bytes a texel) instead of floats */
	if (e == scene_entry) batch_flush("target download");   /* the pending draws are what is being read */
	uint32_t npx = e->width * e->height, n = kind_bytes(e->kind) * npx;
	SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = n };
	SDL_GPUTransferBuffer *xb = SDL_CreateGPUTransferBuffer(gpu(), &xci);
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
	SDL_GPUTexture *down = e->color;
	if (TSCALED(e) && target_lo(e)) {   /* scaled: one sample of each pixel's n x n block, into the 1x copy (nearest: the guest's bytes are a sample, not a blend -- a packed G-buffer averaged is garbage) */
		SDL_GPUBlitInfo bl = { .source = { .texture = e->color, .w = TSX(e, e->width), .h = TSY(e, e->height) }, .destination = { .texture = e->lo, .w = e->width, .h = e->height }, .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_NEAREST };
		SDL_BlitGPUTexture(cmd, &bl); down = e->lo;
	}
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTextureRegion src = { .texture = down, .w = e->width, .h = e->height, .d = 1 };
	SDL_GPUTextureTransferInfo dst = { .transfer_buffer = xb, .pixels_per_row = e->width, .rows_per_layer = e->height };
	SDL_DownloadFromGPUTexture(cp, &src, &dst);
	SDL_EndGPUCopyPass(cp);
	SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
	SDL_WaitForGPUFences(gpu(), true, &fence, 1); SDL_ReleaseGPUFence(gpu(), fence);
	const uint8_t *map = SDL_MapGPUTransferBuffer(gpu(), xb, false);
	if (raw) memcpy(raw, map, n); else texels_to_floats(e->kind, map, out, npx);
	SDL_UnmapGPUTransferBuffer(gpu(), xb);
	SDL_ReleaseGPUTransferBuffer(gpu(), xb);
}
/* an 8-bit target whose guest format is the GPU texture's own byte layout (gfx_target_plain_rgba8): guest memory takes the
 * downloaded bytes as they are -- the float round trip (decode, then encode texel by texel) cost ~3 ms a 960x544 present */
static int target_raw_f16(int kind, const GfxTarget *t) { return kind == TK_F16RAW && (t->format & 0xF1800000u) == 0x01000000u && gfx_target_bpp(t) == 8; }
static int target_raw_ok(const TargetEntry *e, const GfxTarget *t) { return target_raw_f16(e->kind, t) || ((e->kind == TK_U8 || e->kind == TK_U8S) && t->stride == e->width && gfx_target_plain_rgba8(t)); }
static void target_download_to_buffer(TargetEntry *e, uint8_t *out) {   /* as RGBA8, for RECOMP_GFX_CHECK's comparison */
	uint32_t npx = e->width * e->height;
	float *f = malloc(16u * npx); if (!f) { oom_log("target download buffer", 16u * npx); memset(out, 0, 4u * npx); return; }
	target_download_floats(e, f);
	floats_to_texels(TK_U8, f, out, npx); free(f);
}
static void textures_invalidate(uint32_t lo, uint32_t hi);
static const char *sync_why = "";   /* for the trace: what asked for this download */
/* RECOMP_GPU_ROWS_OFF=1: every texture-view read downloads its whole target, as before target_download_rows (an A/B switch) */
static int rows_off(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_GPU_ROWS_OFF"); v = e && *e == '1'; } return v; }
/* rows [y0, y1) of a plain RGBA8 target (target_raw_ok) -> guest memory, the rest left GPU-newer (gpu_dirty stays): a small
 * texture inside a big target in a layout no view serves (LittleBigPlanet: a 32x32 U8 texture inside a 768x1024 target,
 * read every frame -- the whole 3 MB came down for 1 KB, 2-4 ms of a 8.3 ms frame at 120 fps). target_rows.h */
static void target_download_rows(TargetEntry *e, uint32_t y0, uint32_t y1) {
	if (e->rows_gen == e->gen && e->rows_y0 <= y0 && e->rows_y1 >= y1) return;   /* those rows of this content are down already */
	if (e == scene_entry) batch_flush("target download");
	uint64_t tdl0 = us_now(); n_tgt_downloads++;
	const uint32_t rows = y1 - y0, rb = 4u * e->width, n = rb * rows;
	SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = n };
	SDL_GPUTransferBuffer *xb = SDL_CreateGPUTransferBuffer(gpu(), &xci);
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
	SDL_GPUTexture *down = e->color;
	if (TSCALED(e) && target_lo(e)) {   /* as target_download_texels: one sample of each pixel's block, only these rows */
		SDL_GPUBlitInfo bl = { .source = { .texture = e->color, .y = TSY(e, y0), .w = TSX(e, e->width), .h = TSY(e, rows) }, .destination = { .texture = e->lo, .y = y0, .w = e->width, .h = rows }, .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_NEAREST }; /* Senran v28: copy overwrites every texel in rect; fetch reads only own texel */
		SDL_BlitGPUTexture(cmd, &bl); down = e->lo;
	}
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTextureRegion src = { .texture = down, .y = y0, .w = e->width, .h = rows, .d = 1 };
	SDL_GPUTextureTransferInfo dst = { .transfer_buffer = xb, .pixels_per_row = e->width, .rows_per_layer = rows };
	SDL_DownloadFromGPUTexture(cp, &src, &dst);
	SDL_EndGPUCopyPass(cp);
	SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
	SDL_WaitForGPUFences(gpu(), true, &fence, 1); SDL_ReleaseGPUFence(gpu(), fence);
	const uint8_t *map = SDL_MapGPUTransferBuffer(gpu(), xb, false);
	const uint32_t at = e->addr + y0 * rb;
	gwatch_write_begin(at, n); memcpy(G(at), map, n); gwatch_write_end(at, n);
	SDL_UnmapGPUTransferBuffer(gpu(), xb);
	SDL_ReleaseGPUTransferBuffer(gpu(), xb);
	e->rows_gen = e->gen; e->rows_y0 = y0; e->rows_y1 = y1;
	textures_invalidate(at, at + n);
	t_tgt_download += us_now() - tdl0;
	if (trace_sync()) fprintf(stderr, "gpu trace: download rows %u-%u of target %#x %ux%u to guest %s\n", y0, y1, e->addr, e->width, e->height, sync_why);
	if (hitch_log() && us_now() - tdl0 > 1000) fprintf(stderr, "    gpu hitch: rows %u-%u of target %#x %ux%u downloaded to guest memory %s in %.2f ms\n", y0, y1, e->addr, e->width, e->height, sync_why, (us_now() - tdl0) / 1e3);
}
/* the GPU colour texture -> guest memory, in the game's declared format, exactly as gfx_soft.c's
 * target_write would have stored the same colours (so a CPU-fallback draw, a texture that reads
 * this memory in another format or layout, present and RECOMP_SHOT all see the real bytes) */
static void target_download_body(TargetEntry *e);
/* A target the GPU drew into, then left there (read-armed after its scene, readback_enqueue), whose memory the game's
 * CPU then wrote -- Phantasy Star Nova renders 512x512 targets during a load, then streams BC1 textures into the same
 * memory: the store reaches the read watch only (a page stamped, "read" reported), the target stays GPU-dirty, and
 * the textures' first bind brought the target down over them (colour noise on every material there, 2026-11-19). So a
 * download while the target has had no new GPU content since it was armed keeps the guest bytes of the pages stamped
 * since (gwatch_keep_*), and the target is then CPU-newer: re-uploaded, merged, before its next GPU use. */
static void target_download_to_guest(TargetEntry *e) {
	GwatchKeep *keep = 0;
	if (e->arm_clock && e->arm_gen == e->gen) { GfxTarget t = target_entry_as_gfx(e); keep = gwatch_keep_begin(e->addr, (uint32_t)gfx_target_bpp(&t) * e->width * e->height, e->arm_clock); }
	target_download_body(e);
	const uint32_t kept = gwatch_keep_end(keep);
	if (kept) {
		e->cpu_dirty = 1; e->arm_clock = 0;
		if (trace_sync()) fprintf(stderr, "gpu trace: download target %#x kept %u pages the CPU wrote since its last scene\n", e->addr, kept);
		{ static int said; if (!said++) fprintf(stderr, "    gpu: target %#x came down to guest memory the game had written since (%u pages kept): its later writes win\n", e->addr, kept); }
	}
}
static void target_download_body(TargetEntry *e) {
	if (trace_sync()) fprintf(stderr, "gpu trace: download target %#x to guest %s (after %u gpu + %u software draws)\n", e->addr, sync_why, n_gpu_draws, n_fallback);
	uint64_t tdl0 = us_now(); n_tgt_downloads++;
	uint32_t npx = e->width * e->height;
	GfxTarget t = target_entry_as_gfx(e);
	uint32_t gbytes = (uint32_t)gfx_target_bpp(&t) * npx;
	if (target_raw_ok(e, &t)) {
		if (target_raw_f16(e->kind, &t)) {
			uint8_t *raw = malloc(gbytes);
			if (!raw) { oom_log("target download", gbytes); return; }   /* Senran v36: gpu_dirty stays set */
			target_download_texels(e, 0, raw);
			gwatch_write_begin(e->addr, gbytes); gfx_encode_target_raw(&t, raw); gwatch_write_end(e->addr, gbytes);
			free(raw);
		} else {
			gwatch_write_begin(e->addr, gbytes); target_download_texels(e, 0, G(e->addr)); gwatch_write_end(e->addr, gbytes);
		}
		e->gpu_dirty = 0;
		textures_invalidate(e->addr, e->addr + gbytes);
		t_tgt_download += us_now() - tdl0;
		if (hitch_log() && us_now() - tdl0 > 1000) fprintf(stderr, "    gpu hitch: target %#x %ux%u downloaded to guest memory %s in %.2f ms\n", e->addr, e->width, e->height, sync_why, (us_now() - tdl0) / 1e3);
		return;
	}
	float *f = malloc(16u * npx); if (!f) { oom_log("target download floats", 16u * npx); return; }   /* Senran v36: gpu_dirty stays set */
	target_download_floats(e, f);
	{	/* RECOMP_GPU_TRACE_ADDR=hexaddr: every download that writes that guest address (which target, why) -- what found a
		 * stale float target clobbering Killzone's glass strip (2026-10-17) */
		static uint32_t ta = 1; if (ta == 1) { const char *v = getenv("RECOMP_GPU_TRACE_ADDR"); ta = v ? (uint32_t)strtoul(v, 0, 16) : 0; }
		if (ta && ta >= e->addr && ta < e->addr + gbytes)
			fprintf(stderr, "gpu trace addr: download target %#x fmt %#x %ux%u kind %d (frame %llu) %s writes %#x\n", e->addr, t.format, e->width, e->height, e->kind, (unsigned long long)gpu_frame_no, sync_why, ta);
	}
	gwatch_write_begin(e->addr, gbytes);   /* one call opens the pages under a watched texture, instead of a write fault per page */
	gfx_encode_target_f32(&t, f);
	gwatch_write_end(e->addr, gbytes);
	{ static uint32_t ta = 1, last = 0xdeadbeef; if (ta == 1) { const char *v = getenv("RECOMP_GPU_TRACE_ADDR"); ta = v ? (uint32_t)strtoul(v, 0, 16) : 0; }
	  if (ta && ta >= e->addr && ta < e->addr + gbytes && RD32(ta) != last) { last = RD32(ta); fprintf(stderr, "gpu trace addr: frame %llu: %#x now holds %#x\n", (unsigned long long)gpu_frame_no, ta, last); } }
	if (trace_sync() && npx > 10 * e->width + 10) fprintf(stderr, "gpu trace:   download (10,10) = %g %g %g -> guest word %#x\n", f[4 * (10 * e->width + 10)], f[4 * (10 * e->width + 10) + 1], f[4 * (10 * e->width + 10) + 2], RD32(e->addr + 4 * (10 * e->width + 10)));
	free(f);
	e->gpu_dirty = 0;
	textures_invalidate(e->addr, e->addr + gbytes);
	t_tgt_download += us_now() - tdl0;
	if (hitch_log() && us_now() - tdl0 > 1000) fprintf(stderr, "    gpu hitch: target %#x %ux%u downloaded to guest memory %s in %.2f ms\n", e->addr, e->width, e->height, sync_why, (us_now() - tdl0) / 1e3);
}

/* ---------------------------------------------------------------- pipelines */
typedef struct PipeEntry {
	uint32_t vprog, fprog;
	GfxBlend blend; int cull; int cull_sdl; uint32_t depth_func; int depth_write;   /* cull_sdl: the SDL cull mode this draw's cull + viewport flip resolve to */
	uint8_t stencil_func, stencil_fail, depth_fail, depth_pass, stencil_cmask, stencil_wmask, stencil_ref;
	uint8_t two_sided_stencil, back_stencil_func, back_stencil_fail, back_depth_fail, back_depth_pass;
	int has_depth, ckind; uint8_t depthf, killf;   /* killf: census rame, fragment program contains KILL (cached at creation, no per-draw program scan) */   /* ckind: the colour target's kind; depthf: Senran v72 fragment uses DEPTHF (from the real program at pipeline creation) */
	int depth_ok, stencil_ok;   /* the bound depth/stencil surface's own format: an S8-only surface
	                             * must not depth-test, a depth-only one must not stencil-test */
	uint8_t fp_disabled;       /* sceGxmSetFrontFragmentProgramEnable(..., DISABLED): no colour write */
	int8_t dbf, dbu;           /* GfxDraw.depth_bias_factor / _units */
	uint8_t dbs;               /* the render scale the slope factor was multiplied by (bias_scale; 0 without a slope factor) */
	SDL_GPUGraphicsPipeline *pipe; int pending;   /* pending: a build worker is creating pipe (gpu_async) */
	const void *vse, *fse;            /* the ShaderEntries: a program's variants (cube_mask, snap_mask) share its hash */
	const int *smp_units; int nsmp;   /* points at the fragment ShaderEntry's own arrays */
	int fetch;                         /* the fragment shader samples the framebuffer copy at binding nsmp (fetch mode 1 only: a framebuffer-fetch program needs nothing bound or copied) */
	uint32_t hkey; int hnext; uint64_t used;   /* the table's hash index (pipe_key_hash, bucket chain: index + 1) and last use (LRU) */
	uint8_t low, prebuilt;   /* as ShaderEntry's */
	SDL_GPUGraphicsPipeline *mv_pipe; uint8_t mv_tried; const void *mv_vse;   /* the motion pass's pipeline for this one's draws (mv_pipeline) and its vertex shader (the motion variant) */
} PipeEntry;
/* The pipeline table: a hash index, and when full the least recently used pipeline goes (after the batch's draws that
 * use it). It was a fixed 2048 with a linear search per draw and no eviction; a 10-minute Killzone session with
 * render-scale changes (the slope bias and the snap variants make pipelines per scale) filled it, and from then on
 * every draw wanting a new pipeline went to the software path -- each one a 6 ms download and re-upload of the HDR
 * target, ~200 ms frames whenever a new effect or area came into view (2026-10-17). */
#define MAXPIPE 4096
#define PIPE_HASH 4096
static void pipeline_build(PipeJob *j) {
	j->ci.target_info.color_target_descriptions = &j->ctd;
	if (!j->ci.vertex_shader && j->vse) j->ci.vertex_shader = j->vse->shader;   /* (queued while they compiled: gpu_overlap) */
	if (!j->ci.fragment_shader && j->fse) j->ci.fragment_shader = j->fse->shader;
	if (!j->ci.vertex_shader || !j->ci.fragment_shader) {   /* a shader that failed to compile: no pipeline -- its draws are dropped at the flush */
		fprintf(stderr, "    gpu: pipeline %#x/%#x: a shader failed to build\n", j->vprog, j->fprog);
		j->p->pipe = 0; __atomic_store_n(&j->p->pending, 0, __ATOMIC_RELEASE);
		if (j->warm) { __atomic_add_fetch(&prep_built, 1, __ATOMIC_RELAXED); warm_unref(j->vse); warm_unref(j->fse); free(j->p); }
		return;
	}
	uint64_t tpb0 = us_now();
#ifdef RECOMP_MTL_ARCHIVE
	if (mtl_archive_on) { ShaderEntry *v = j->vse, *f = j->fse;   /* this machine's archive: every pipeline a draw or a recipe makes (a predicted shader's too, once a draw uses it), not the predicted pass's own guesses; and its shaders' libraries while they have none */
		const int guess = j->warm && ((v && v->pred) || (f && f->pred));
		mtl_archive_want(!guess, v ? __atomic_exchange_n(&v->lib_key, 0, __ATOMIC_ACQ_REL) : 0, f ? __atomic_exchange_n(&f->lib_key, 0, __ATOMIC_ACQ_REL) : 0); }
#endif
	SDL_GPUGraphicsPipeline *pp = gfx_pipeline_create(gpu(), &j->ci);
#ifdef RECOMP_MTL_ARCHIVE
	if (mtl_archive_on) mtl_archive_want_clear();   /* (if SDL made none) */
#endif
	uint64_t dt = us_now() - tpb0; __atomic_add_fetch(&t_pipe_build, dt, __ATOMIC_RELAXED); __atomic_add_fetch(&n_pipe_builds, 1, __ATOMIC_RELAXED);
	{	static int on = -1; static uint64_t tus; static uint32_t tn, tslow, tmax;   /* RECOMP_PIPE_TOTALS=1 (ANDROID-PERF-03's measure): this session's pipeline creation so far, every 25 */
		if (on < 0) on = getenv("RECOMP_PIPE_TOTALS") && *getenv("RECOMP_PIPE_TOTALS") == '1';
		if (on) { uint64_t us = __atomic_add_fetch(&tus, dt, __ATOMIC_RELAXED); uint32_t sl = dt > 16000 ? __atomic_add_fetch(&tslow, 1, __ATOMIC_RELAXED) : __atomic_load_n(&tslow, __ATOMIC_RELAXED), k = __atomic_add_fetch(&tn, 1, __ATOMIC_RELAXED);
			if ((uint32_t)dt > __atomic_load_n(&tmax, __ATOMIC_RELAXED)) __atomic_store_n(&tmax, (uint32_t)dt, __ATOMIC_RELAXED);
			if (k % 25 == 0) fprintf(stderr, "    gpu: pipeline totals: %u created in %.0f ms (%u over 16 ms, slowest %.1f ms)\n", k, us / 1e3, sl, __atomic_load_n(&tmax, __ATOMIC_RELAXED) / 1e3); } }
	if (hitch_log() && (dt > 300 || j->async) && !j->p->prebuilt) fprintf(stderr, "    gpu hitch: pipeline %#x/%#x created in %.2f ms%s\n", j->vprog, j->fprog, dt / 1e3, j->async ? " (by a worker)" : "");
	if (!pp) fprintf(stderr, "    gpu: pipeline %#x/%#x: %s\n", j->vprog, j->fprog, SDL_GetError());
	j->p->pipe = pp;
	__atomic_store_n(&j->p->pending, 0, __ATOMIC_RELEASE);
	warm_done(j->wkey, 'p', pp != 0);
	if (j->warm) __atomic_add_fetch(&prep_built, 1, __ATOMIC_RELAXED);
	if (j->warm) { if (pp) warm_release(0, pp); warm_unref(j->vse); warm_unref(j->fse); free(j->p); }   /* (its shaders' last reference releases them) */
}
static int pipeline_pending(const PipeEntry *p) { return p && __atomic_load_n(&p->pending, __ATOMIC_ACQUIRE); }
static PipeEntry pipelines[MAXPIPE]; static int npipelines; static int pipe_head[PIPE_HASH]; static uint64_t pipe_clock; static uint32_t n_pipe_evictions;
static uint32_t pipe_key_hash(const GfxDraw *d, const void *vs, const void *fs, int has_depth, int ckind, int depth_ok, int stencil_ok, int cull_sdl, int dbs) {
	uint64_t h = 1469598103934665603ULL;
#define PH(v) do { h ^= (uint64_t)(v); h *= 1099511628211ULL; } while (0)
	PH((uintptr_t)vs); PH((uintptr_t)fs); PH((uint32_t)d->cull); PH((uint32_t)cull_sdl); PH(d->depth_func); PH((uint32_t)d->depth_write);
	PH(d->stencil_func | (uint32_t)d->stencil_fail << 8 | (uint32_t)d->depth_fail << 16 | (uint32_t)d->depth_pass << 24); PH(d->stencil_cmask | (uint32_t)d->stencil_wmask << 8);
	PH(d->two_sided_stencil | (uint32_t)d->back_stencil_func << 8 | (uint32_t)d->back_stencil_fail << 16 | (uint32_t)d->back_depth_fail << 20 | (uint32_t)d->back_depth_pass << 24);
	{ const uint8_t *b = (const uint8_t *)&d->blend; for (size_t i = 0; i < sizeof d->blend; i++) PH(b[i]); }
	PH((uint32_t)has_depth | (uint32_t)ckind << 4 | (uint32_t)depth_ok << 8 | (uint32_t)stencil_ok << 9 | (uint32_t)d->fp_disabled << 10);
	PH((uint8_t)d->depth_bias_factor | (uint32_t)(uint8_t)d->depth_bias_units << 8 | (uint32_t)dbs << 16);
#undef PH
	return (uint32_t)(h ^ (h >> 32));
}
static int batch_uses_pipe(const PipeEntry *p);
/* the least recently used pipeline not being built, out of the table (0: every one is being built) */
static PipeEntry *pipe_evict(void) {
	PipeEntry *v = 0;
	for (int i = 0; i < npipelines; i++) { PipeEntry *p = &pipelines[i]; if (!pipeline_pending(p) && (!v || p->used < v->used)) v = p; }
	if (!v) return 0;
	if (batch_uses_pipe(v)) batch_flush("pipeline evicted");
	int idx = (int)(v - pipelines) + 1;
	for (int *link = &pipe_head[v->hkey % PIPE_HASH]; *link; link = &pipelines[*link - 1].hnext) if (*link == idx) { *link = v->hnext; break; }
	if (v->pipe) SDL_ReleaseGPUGraphicsPipeline(gpu(), v->pipe);
	if (v->mv_pipe) SDL_ReleaseGPUGraphicsPipeline(gpu(), v->mv_pipe);
	if (!n_pipe_evictions++) fprintf(stderr, "    gpu: the pipeline table is full (%d): the least recently used ones are released from now on\n", npipelines);
	return v;
}
static SDL_GPUCompareOp conv_cmp(uint32_t f) { static const SDL_GPUCompareOp t[8] = {
	SDL_GPU_COMPAREOP_NEVER, SDL_GPU_COMPAREOP_LESS, SDL_GPU_COMPAREOP_EQUAL, SDL_GPU_COMPAREOP_LESS_OR_EQUAL,
	SDL_GPU_COMPAREOP_GREATER, SDL_GPU_COMPAREOP_NOT_EQUAL, SDL_GPU_COMPAREOP_GREATER_OR_EQUAL, SDL_GPU_COMPAREOP_ALWAYS };
	return t[f & 7]; }
static SDL_GPUStencilOp conv_sop(uint8_t o) { static const SDL_GPUStencilOp t[8] = {
	SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_ZERO, SDL_GPU_STENCILOP_REPLACE, SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP,
	SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP, SDL_GPU_STENCILOP_INVERT, SDL_GPU_STENCILOP_INCREMENT_AND_WRAP, SDL_GPU_STENCILOP_DECREMENT_AND_WRAP };
	return t[o & 7]; }
static SDL_GPUBlendFactor conv_factor(uint8_t f) { static const SDL_GPUBlendFactor t[10] = {
	SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_SRC_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR,
	SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR,
	SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA };
	return f < 10 ? t[f] : SDL_GPU_BLENDFACTOR_ONE; }
/* SceGxmBlendFunc: 0 NONE, 1 ADD, 2 SUBTRACT, 3 REVERSE_SUBTRACT, 4 MIN, 5 MAX -- MIN/MAX take the
 * raw source/destination values on real hardware (SDL_GPU's own doc comment agrees: no factors
 * mentioned), matching gfx_soft.c's blend_apply; the caller forces both factors to ONE for those
 * two so a factor that would otherwise scale them first can't. */
static SDL_GPUBlendOp conv_blendop(uint8_t f) { static const SDL_GPUBlendOp t[6] = {
	SDL_GPU_BLENDOP_ADD, SDL_GPU_BLENDOP_ADD, SDL_GPU_BLENDOP_SUBTRACT, SDL_GPU_BLENDOP_REVERSE_SUBTRACT,
	SDL_GPU_BLENDOP_MIN, SDL_GPU_BLENDOP_MAX };
	return f < 6 ? t[f] : SDL_GPU_BLENDOP_ADD; }

static SDL_GPUShader *null_fragment_shader(void);   /* (below, with the other built-in shaders) */
/* RECOMP_GPU_NULL_FS=0: a colour-masked draw runs its real fragment program behind a zero write mask, as before */
static int null_fs_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_GPU_NULL_FS"); v = !(e && *e && *e == '0'); } return v; }
/* a depth bias's slope term is the factor times the triangle's depth slope per pixel, and at render scale n the GPU's
 * pixels are n times smaller than the Vita's: the same surface has 1/n of the slope per pixel and got 1/n of the bias the
 * game asked for. Killzone's decals (factor -2) at 3x kept the constant term only, enough up close; on distant walls at
 * a glancing angle, where the slope term is most of it, they flickered in and out as the camera moved (2026-10-17). */
static int bias_scale(const GfxDraw *d) { return d->depth_bias_factor ? (scene_sx > scene_sy ? scene_sx : scene_sy) : 0; }
/* the pipeline get_pipeline builds for this draw state and these shaders (the shader recipes' warm-up builds the same outside
 * the table); *null_fs_io: a colour-masked draw's empty fragment shader (null_fs_on), decided here when < 0. The colour
 * target's description goes to *ctd_out: the caller points ci at its own copy (pipeline_build). */
static void pipe_create_info(const GfxDraw *d, const ShaderEntry *vs, const ShaderEntry *fs, int has_depth, int ckind, int depth_ok, int stencil_ok, int cull_sdl, int *null_fs_io,
                             SDL_GPUGraphicsPipelineCreateInfo *ci_out, SDL_GPUColorTargetDescription *ctd_out) {
	const int dbs = bias_scale(d);
	int dbg_noblend = getenv("RECOMP_GPU_DEBUG_NOBLEND") != 0, dbg_nodepth = getenv("RECOMP_GPU_DEBUG_NODEPTH") != 0;   /* TEMP diagnostics */
	SDL_GPUColorTargetBlendState bs = {0};
	int cf = d->blend.color_func, af = d->blend.alpha_func;
	/* SCE_GXM_BLEND_FUNC_NONE (0) on a channel: the source passes through unblended, i.e. ADD with
	 * factors ONE/ZERO -- not the ZERO/ONE factors the blend info happens to carry (gfx_soft.c's
	 * blend_apply has the same rule; Unit 13's SSAO pass is func NONE, mask R) */
	/* TEMP diagnostic (RECOMP_GPU_FETCH_NOBLEND=1): a program that blends itself through FRAGCOLOR gets no fixed-function blend on top */
	int fetch_noblend = fs->fetch && getenv("RECOMP_GPU_FETCH_NOBLEND");
	if (d->blend.present && !dbg_noblend && !fetch_noblend && (cf || af)) {
		bs.enable_blend = true;
		bs.src_color_blendfactor = cf == 0 || cf >= 4 ? SDL_GPU_BLENDFACTOR_ONE : conv_factor(d->blend.color_src);
		bs.dst_color_blendfactor = cf == 0 ? SDL_GPU_BLENDFACTOR_ZERO : cf >= 4 ? SDL_GPU_BLENDFACTOR_ONE : conv_factor(d->blend.color_dst);
		bs.color_blend_op = conv_blendop(cf);
		bs.src_alpha_blendfactor = af == 0 || af >= 4 ? SDL_GPU_BLENDFACTOR_ONE : conv_factor(d->blend.alpha_src);
		bs.dst_alpha_blendfactor = af == 0 ? SDL_GPU_BLENDFACTOR_ZERO : af >= 4 ? SDL_GPU_BLENDFACTOR_ONE : conv_factor(d->blend.alpha_dst);
		bs.alpha_blend_op = conv_blendop(af);
	}
	if (fs->fzero) {   /* a FRAGCOLOR program's blend-unit variant (gfx_gpu_draw: no GXM blend of its own): the module outputs X (and 1 - K), the target supplies the colour it read */
		int c = fs->fzero, lerp = c == USSE_FB_LERP_KEEP || c == USSE_FB_LERP_OVER || c == USSE_FB_LERP_ALL || c == USSE_FB_LERP_ASQ;
		bs.enable_blend = true; bs.color_blend_op = bs.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
		bs.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
		bs.dst_color_blendfactor = lerp ? SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA : SDL_GPU_BLENDFACTOR_ONE;
		bs.src_alpha_blendfactor = c == USSE_FB_LERP_KEEP || c == USSE_FB_LERP_ALL ? SDL_GPU_BLENDFACTOR_ZERO : c == USSE_FB_LERP_ASQ ? SDL_GPU_BLENDFACTOR_SRC_ALPHA : SDL_GPU_BLENDFACTOR_ONE;   /* LERP_ASQ: the module's alpha is 1 - K = src_a, squared by SRC_ALPHA; ADD_ASQ's is X_a = src_a^2 already */   /* keep: the source alpha is 1 - K, not the target's; all: K * target alpha here, X's alpha added by its second draw */
		bs.dst_alpha_blendfactor = c == USSE_FB_ADD_REPLACE ? SDL_GPU_BLENDFACTOR_ZERO : c == USSE_FB_LERP_OVER || c == USSE_FB_LERP_ALL ? SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA : c == USSE_FB_ADD_ASQ || c == USSE_FB_LERP_ASQ ? SDL_GPU_BLENDFACTOR_DST_ALPHA : SDL_GPU_BLENDFACTOR_ONE;   /* *_ASQ: dst_a^2 */
	}
	/* Senran v27: an identity blend (ADD ONE/ZERO on both channels) is a no-op; don't
	 * enable fixed-function blending for it (bit-exact, may save tile blend work). */
	if (bs.enable_blend && !fs->fzero && bs.color_blend_op == SDL_GPU_BLENDOP_ADD && bs.alpha_blend_op == SDL_GPU_BLENDOP_ADD
	    && bs.src_color_blendfactor == SDL_GPU_BLENDFACTOR_ONE && bs.dst_color_blendfactor == SDL_GPU_BLENDFACTOR_ZERO
	    && bs.src_alpha_blendfactor == SDL_GPU_BLENDFACTOR_ONE && bs.dst_alpha_blendfactor == SDL_GPU_BLENDFACTOR_ZERO)
		bs.enable_blend = false;
	/* SceGxmColorMask (A=1 R=2 G=4 B=8) -> SDL_GPUColorComponentFlags (R=1 G=2 B=4 A=8); forced to
	 * nothing when the fragment program itself is disabled (depth/stencil still ran, above) */
	if (d->fp_disabled) { bs.enable_color_write_mask = true; bs.color_write_mask = 0; }
	else if (d->blend.present && (d->blend.mask & 0xf) != 0xf) {
		bs.enable_color_write_mask = true;
		bs.color_write_mask = (uint8_t)((d->blend.mask & 2 ? 1 : 0) | (d->blend.mask & 4 ? 2 : 0) | (d->blend.mask & 8 ? 4 : 0) | (d->blend.mask & 1 ? 8 : 0));
	}
	SDL_GPUColorTargetDescription ctd = { .format = kind_format(ckind), .blend_state = bs };
	SDL_GPUDepthStencilState dss = {0};
	has_depth = has_depth && !dbg_nodepth;
	int dtest = has_depth && depth_ok;
	dss.enable_depth_test = dtest; dss.enable_depth_write = dtest && d->depth_write; dss.compare_op = conv_cmp(d->depth_func);
	/* ALWAYS with keep/keep/keep is a no-op; ALWAYS with a write op (Unit 13 draws its clip masks
	 * that way: always, depth-pass INCR) is not -- skipping those dropped the mask entirely */
	int fst = d->stencil_func != 7 || d->stencil_fail || d->depth_fail || d->depth_pass;
	int bst = d->two_sided_stencil && (d->back_stencil_func != 7 || d->back_stencil_fail || d->back_depth_fail || d->back_depth_pass);
	dss.enable_stencil_test = has_depth && stencil_ok && (fst || bst);
	/* Senran v27: ALWAYS + no depth write + no stencil is a depth no-op; don't enable
	 * the depth test for it (bit-exact). Stencil keeps it: depth-fail ops read the result. */
	if (dss.enable_depth_test && d->depth_func == 7 && !d->depth_write && !dss.enable_stencil_test)
		dss.enable_depth_test = false;
	SDL_GPUStencilOpState fsos = { conv_sop(d->stencil_fail), conv_sop(d->depth_pass), conv_sop(d->depth_fail), conv_cmp(d->stencil_func) };
	SDL_GPUStencilOpState bsos = d->two_sided_stencil
		? (SDL_GPUStencilOpState){ conv_sop(d->back_stencil_fail), conv_sop(d->back_depth_pass), conv_sop(d->back_depth_fail), conv_cmp(d->back_stencil_func) }
		: fsos;
	dss.front_stencil_state = fsos; dss.back_stencil_state = bsos; dss.compare_mask = d->stencil_cmask; dss.write_mask = d->stencil_wmask;

	/* A draw with its fragment program disabled (sceGxmSetFrontFragmentProgramEnable DISABLED: Uncharted's
	 * ~80 shadow casters and its stencil light volumes a frame, Unit 13's clip masks) writes depth and
	 * stencil only. Its pipeline gets a fragment shader that does nothing instead of the real program
	 * behind the zero colour mask above: no texture lookups or bindings (gfx_gpu_draw's nsmp/fetch gate),
	 * no FRAGCOLOR copy and pass split, and no fragment work on the GPU for pixels that keep nothing.
	 * Not for a program that KILLs or writes depth (DEPTHF): those decide what the depth/stencil pass
	 * does, and the software reference runs them (gfx_soft.c: its no-colour store comes after the shader). */
	int null_fs = *null_fs_io > 0;
	if (*null_fs_io < 0 && d->fp_disabled && null_fs_on()) {
		const UsseProgram *fp = usse_get(d->fprog); const UsseFragLayout *fl = usse_fragment_layout(fp);
		null_fs = !(fl && fl->discard_used) && !usse_program_uses_kill(fp) && !usse_program_uses_depthf(fp) && null_fragment_shader() != 0;
	}
	*null_fs_io = null_fs;
	SDL_GPUGraphicsPipelineCreateInfo ci = {0};   /* (filled here, copied out at the end) */
	ci.vertex_shader = vs->shader; ci.fragment_shader = null_fs ? null_fragment_shader() : fs->shader;
	ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
	/* SceGxmCullMode: gfx_soft.c's record_tri now culls (CULL_CW/CCW against the NDC winding,
	 * independent of the viewport), checked by diffing its own output on Unit 13's frame 596
	 * against itself with culling compiled out -- byte-identical, because an opaque 3D scene's
	 * back faces are already hidden behind its front faces by the depth test, so culling them
	 * doesn't move a pixel there; a real test of the winding *direction* needs a scene where it's
	 * visible. Mapping the same cull_mode here (either BACK-for-CW or the reverse) measurably
	 * changed Unit 13's 596 GPU replay against the software reference it's checked against (its sky
	 * gradient, specifically) -- so the winding convention this pipeline's CCW front_face implies
	 * isn't pinned down yet; left off (as before) rather than guessed at. */
	ci.rasterizer_state.cull_mode = (SDL_GPUCullMode)cull_sdl;   /* resolved by the caller from SceGxmCullMode and the viewport's y flip (see gfx_gpu_draw) */
	ci.rasterizer_state.front_face = GXM_FRONT_FACE;
	ci.rasterizer_state.enable_depth_clip = false;   /* clamp, not clip: gfx_soft.c (the reference) never discards a fragment for its z being outside [0,w], only for failing the depth test */
	if (d->depth_bias_factor || d->depth_bias_units) {   /* polygon offset (GfxDraw.depth_bias_*): units in the depth format's steps, factor on the slope */
		ci.rasterizer_state.enable_depth_bias = true; ci.rasterizer_state.depth_bias_constant_factor = (float)d->depth_bias_units;
		ci.rasterizer_state.depth_bias_slope_factor = d->depth_bias_factor * dbs * 0.25f;   /* dbs is in quarter units (bias_scale) */ ci.rasterizer_state.depth_bias_clamp = 0;   /* (bias_scale) */
	}
	ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
	ci.depth_stencil_state = dss;
	ci.target_info.num_color_targets = 1;   /* (the colour target: the job's copy of ctd, pipeline_build) */
	ci.target_info.has_depth_stencil_target = has_depth; ci.target_info.depth_stencil_format = depth_format();
	*ci_out = ci; *ctd_out = ctd;
}
static uint32_t n_pipes_made;   /* get_pipeline's new entries (a recipe's prebuild counts its own) */
static uint64_t pipe_warm_key(uint64_t vkey, uint64_t fkey, const int32_t v[NPV]) {   /* a pipeline's key in warm.txt: its shaders' and pipe_state's record */
	uint64_t w[NPV + 4]; w[0] = vkey; w[1] = fkey;
	for (int k = 0; k < NPV; k++) w[2 + k] = (uint32_t)v[k];
	w[NPV + 2] = (uint64_t)depth_format(); w[NPV + 3] = (uint64_t)(v[6] && null_fs_on());
	return hash_bytes(w, sizeof w);
}
/* null_fs: -1 decided here (a draw), else its recipe's; low: a shader recipe's prebuild (bq_head[2]) */
static PipeEntry *get_pipeline(const GfxDraw *d, const ShaderEntry *vs, const ShaderEntry *fs, int has_depth, int ckind, int depth_ok, int stencil_ok, int cull_sdl, int null_fs_rec, int low) {
	int dbs = bias_scale(d);
	uint32_t hk = pipe_key_hash(d, vs, fs, has_depth, ckind, depth_ok, stencil_ok, cull_sdl, dbs);
	for (int i = pipe_head[hk % PIPE_HASH]; i; i = pipelines[i - 1].hnext) {
		PipeEntry *p = &pipelines[i - 1];
		if (p->hkey == hk && p->vprog == vs->hash && p->fprog == fs->hash && p->vse == vs && p->fse == fs && p->cull == d->cull && p->cull_sdl == cull_sdl && p->depth_func == d->depth_func && p->depth_write == d->depth_write
		    && p->stencil_func == d->stencil_func && p->stencil_fail == d->stencil_fail && p->depth_fail == d->depth_fail && p->depth_pass == d->depth_pass
		    && p->two_sided_stencil == d->two_sided_stencil && p->back_stencil_func == d->back_stencil_func && p->back_stencil_fail == d->back_stencil_fail
		    && p->back_depth_fail == d->back_depth_fail && p->back_depth_pass == d->back_depth_pass
		    && p->stencil_cmask == d->stencil_cmask && p->stencil_wmask == d->stencil_wmask   /* the reference is dynamic state, not part of the pipeline */
		    && !memcmp(&p->blend, &d->blend, sizeof(GfxBlend)) && p->has_depth == has_depth && p->ckind == ckind
		    && p->depth_ok == depth_ok && p->stencil_ok == stencil_ok && p->fp_disabled == d->fp_disabled && p->dbf == d->depth_bias_factor && p->dbu == d->depth_bias_units && p->dbs == dbs)
			{
				if (!low) {
					p->used = ++pipe_clock;
					if (p->prebuilt) { p->prebuilt = 0; rc.used_pp++; }
					if (p->low) { p->low = 0; if (pipeline_pending(p)) bq_promote(0, p); }
				}
				return p;
			}
	}
	static int cap = -1; if (cap < 0) { const char *e = getenv("RECOMP_GPU_PIPE_CAP"); cap = e && atoi(e) > 0 && atoi(e) < MAXPIPE ? atoi(e) : MAXPIPE; }   /* (a smaller table to test eviction) */
	PipeEntry *p = npipelines < cap ? &pipelines[npipelines++] : pipe_evict();
	if (!p) return 0;   /* (every entry being built at once: this draw takes the software path) */
	memset(p, 0, sizeof *p); p->hkey = hk; p->used = ++pipe_clock; p->low = p->prebuilt = (uint8_t)low; n_pipes_made++; p->hnext = pipe_head[hk % PIPE_HASH]; pipe_head[hk % PIPE_HASH] = (int)(p - pipelines) + 1;
	p->vprog = vs->hash; p->fprog = fs->hash; p->blend = d->blend;   /* the programs by content: the patcher moves them between frames */ p->cull = d->cull; p->cull_sdl = cull_sdl; p->depth_func = d->depth_func; p->depth_write = d->depth_write;
	p->stencil_func = d->stencil_func; p->stencil_fail = d->stencil_fail; p->depth_fail = d->depth_fail; p->depth_pass = d->depth_pass;
	p->two_sided_stencil = d->two_sided_stencil; p->back_stencil_func = d->back_stencil_func; p->back_stencil_fail = d->back_stencil_fail;
	p->back_depth_fail = d->back_depth_fail; p->back_depth_pass = d->back_depth_pass;
	p->stencil_cmask = d->stencil_cmask; p->stencil_wmask = d->stencil_wmask; p->stencil_ref = d->stencil_ref; p->has_depth = has_depth; p->ckind = ckind;
	p->depth_ok = depth_ok; p->stencil_ok = stencil_ok; p->fp_disabled = d->fp_disabled; p->dbf = d->depth_bias_factor; p->dbu = d->depth_bias_units; p->dbs = (uint8_t)dbs;
	p->smp_units = fs->smp_units; p->nsmp = fs->nsmp; p->fetch = fs->fetch == 1; p->vse = vs; p->fse = fs; p->depthf = (uint8_t)usse_program_uses_depthf(usse_get(d->fprog)); p->killf = (uint8_t)usse_program_uses_kill(usse_get(d->fprog));   /* v72: d->fprog is the guest address here */

	int null_fs = null_fs_rec; SDL_GPUGraphicsPipelineCreateInfo ci; SDL_GPUColorTargetDescription ctd;
	pipe_create_info(d, vs, fs, has_depth, ckind, depth_ok, stencil_ok, cull_sdl, &null_fs, &ci, &ctd);
	if (null_fs) { p->nsmp = 0; p->smp_units = 0; p->fetch = 0; }   /* gfx_gpu_draw binds nothing and takes no framebuffer copy for it */
	int32_t v[NPV]; pipe_state(d, has_depth, ckind, depth_ok, stencil_ok, cull_sdl, null_fs, v);
	BuildJob bj = { .is_pipe = 1, .low = low, .pj = { p, ci, ctd, d->vprog, d->fprog, us_now(), 0, (ShaderEntry *)vs, null_fs ? 0 : (ShaderEntry *)fs, null_fs, 0, vs->wkey && fs->wkey ? pipe_warm_key(vs->wkey, fs->wkey, v) : 0 } };
	p->pending = 1;
	if (!gpu_async() || !build_enqueue(&bj)) pipeline_build(&bj.pj);
	if (!low) recipe_note_pipe(d, vs, fs, has_depth, ckind, depth_ok, stencil_ok, cull_sdl, null_fs);   /* (its own pipe_state: before pipe_create_info's debug overrides) */
	return p;
}

/* ---------------------------------------------------------------- scene/draw */
static GfxTarget scene_target; static int scene_first_draw, scene_soft;

/* ---------------------------------------------------------------- depth/stencil buffers, per surface address
 * One depth texture per depth/stencil surface address (ds_data; the colour address for an old
 * capture), as gfx_soft.c keeps them: a scene that force-loads its depth gets the texture the
 * scene that stored it left behind, on the GPU, without a round trip through guest memory. When
 * the newest content IS in guest memory (nothing GPU-side has written this surface yet: a capture's
 * recorded buffer, a CPU-rendered scene), the preload passes below write it into the texture. */
typedef struct { uint32_t key, w, h, ds_stride, fmt; uint8_t type, sx, sy, msx, msy; SDL_GPUTexture *tex, *pre_z, *pre_s; int gpu_newer; uint64_t used, gen, zgen, used_frame; } DepthEntry;   /* used_frame: gpu_frame_no+1 at last depth_entry_for (v76 idle pre_z/pre_s release) */   /* ds_stride: the surface's row stride in guest memory (GfxTarget.ds_stride; the texture is w = the colour stride wide); msx, msy: the surface's samples a texel of the texture across and down (depth_samples); gen: write_clock at its last change of any kind, zgen: at its last change of the depth plane (an X8U24 view reads only that); fmt, type: the surface's SceGxmDepthStencilFormat and layout (GfxTarget.ds_format/ds_type), what a view of it decodes */
#define MAXDEPTHG 32
static DepthEntry depthsg[MAXDEPTHG]; static uint64_t depthg_clock;
/* the depth surface's samples per pixel of the scene's depth texture: an MSAA_DOWNSCALE scene draws single-sampled at its colour
 * surface's size, while its depth surface keeps every sample (a 4X target's: 2x2 a pixel, its stride twice the width); a 1X target
 * downscaled into a surface half its size, the same. Killzone reads its 4X 384x192 pass's depth back at sample size, 768x384 */
static void depth_samples(const GfxTarget *t, uint8_t *mx, uint8_t *my) {
	*mx = t->scale_mode && t->width && (uint32_t)t->rt_width * (t->ms_x ? t->ms_x : 1u) >= 2u * t->width ? 2 : 1;
	*my = t->scale_mode && t->height && (uint32_t)t->rt_height * (t->ms_y ? t->ms_y : 1u) >= 2u * t->height ? 2 : 1;
}
static DepthEntry *depth_entry_for(const GfxTarget *t, int sx, int sy, int *fresh) {   /* sx, sy: the scene's target's scale */
	uint32_t key = t->ds_data ? t->ds_data : t->data;
	uint8_t mx, my; depth_samples(t, &mx, &my);
	DepthEntry *slot = 0, *oldest = &depthsg[0];
	for (int i = 0; i < MAXDEPTHG; i++) {
		DepthEntry *d = &depthsg[i];
		if (d->key == key && d->w == t->stride && d->h == t->height && d->sx == sx && d->sy == sy) { if (d->fmt != t->ds_format || d->type != t->ds_type || d->msx != mx || d->msy != my) bind_serial++;   /* v91 */
			d->used = ++depthg_clock; d->used_frame = gpu_frame_no + 1; d->fmt = t->ds_format; d->type = t->ds_type; d->msx = mx; d->msy = my; if (fresh) *fresh = 0; return d; }
		if (!d->key && !slot) slot = d;
		if (d->used < oldest->used) oldest = d;
	}
	DepthEntry *d = slot ? slot : oldest;
	if (d->tex) SDL_ReleaseGPUTexture(gpu(), d->tex); if (d->pre_z) SDL_ReleaseGPUTexture(gpu(), d->pre_z); if (d->pre_s) SDL_ReleaseGPUTexture(gpu(), d->pre_s);
	bind_serial++;   /* v91: depth entry created/repurposed */
	memset(d, 0, sizeof *d); d->key = key; d->w = t->stride; d->h = t->height; d->sx = (uint8_t)sx; d->sy = (uint8_t)sy; d->ds_stride = t->ds_stride ? t->ds_stride : t->stride; d->fmt = t->ds_format; d->type = t->ds_type; d->msx = mx; d->msy = my; d->used = ++depthg_clock; d->used_frame = gpu_frame_no + 1; d->gen = d->zgen = ++write_clock;
	SDL_GPUTextureCreateInfo dci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = depth_format(), .usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,   /* SAMPLER: a depth buffer read back as an X8U24 texture is a view of this (target_view) */
		.width = TSX(d, d->w), .height = TSY(d, d->h), .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
	d->tex = SDL_CreateGPUTexture(gpu(), &dci);
	if (!d->tex) rscale_alloc_failed("depth surface", TSX(d, d->w), TSY(d, d->h));
	if (fresh) *fresh = 1;
	return d;
}
static SDL_GPUSampler *nearest_sampler(void) {
	static SDL_GPUSampler *smp;
	if (!smp) { SDL_GPUSamplerCreateInfo ci = {0}; ci.min_filter = ci.mag_filter = SDL_GPU_FILTER_NEAREST; ci.address_mode_u = ci.address_mode_v = ci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE; smp = SDL_CreateGPUSampler(gpu(), &ci); }
	return smp;
}
/* the preload: a full-screen triangle whose fragment writes the decoded depth (gl_FragDepth from an
 * R32F texture), then one pass per stencil bit that REPLACEs that bit where an R8 texture has it
 * set (a fragment can't write stencil; the reference value and write mask per pass can). MSL here, SPIR-V
 * from runtime/gfx/shaders/ for Vulkan (builtin_shader). */
static const char *preload_msl =
	"#include <metal_stdlib>\nusing namespace metal;\n"
	"struct VOut { float4 position [[position]]; };\n"
	"vertex VOut main0(uint vid [[vertex_id]]) { float2 p[3] = { float2(-1,1), float2(3,1), float2(-1,-3) }; VOut o; o.position = float4(p[vid], 0, 1); return o; }\n"
	"struct DOut { float d [[depth(any)]]; };\n"
	"fragment DOut main0_depth(VOut in [[stage_in]], texture2d<float> z [[texture(0)]], sampler s [[sampler(0)]]) { DOut o; o.d = z.read(uint2(in.position.xy)).r; return o; }\n"
	"fragment void main0_stencil(VOut in [[stage_in]], texture2d<float> st [[texture(0)]], sampler s [[sampler(0)]], constant uint &bit [[buffer(0)]]) { if ((uint(st.read(uint2(in.position.xy)).r * 255.0f + 0.5f) & bit) == 0u) discard_fragment(); }\n";   /* (the stencil bytes as R8_UNORM: SDL_GPU samples no integer format; x 255 back to the exact byte) */
/* a built-in shader (the preload, the target views): its MSL where the device takes Metal, else its SPIR-V
 * twin from runtime/gfx/shaders/ (vk_shaders.h: the same arithmetic in GLSL, compiled by vk/build.sh) -- Vulkan on
 * Linux, Windows and Android. A change to one side is made to the other. */
static SDL_GPUShader *builtin_shader(const char *msl, const char *msl_entry, const uint32_t *spv, size_t spv_bytes, SDL_GPUShaderStage stage, Uint32 samplers, Uint32 ubufs) {
	SDL_GPUShaderCreateInfo ci = {0};
	if (SDL_GetGPUShaderFormats(gpu()) & SDL_GPU_SHADERFORMAT_MSL) { ci.code = (const Uint8 *)msl; ci.code_size = strlen(msl) + 1; ci.format = SDL_GPU_SHADERFORMAT_MSL; ci.entrypoint = msl_entry; }
	else { ci.code = (const Uint8 *)spv; ci.code_size = spv_bytes; ci.format = SDL_GPU_SHADERFORMAT_SPIRV; ci.entrypoint = "main"; }
	ci.stage = stage; ci.num_samplers = samplers; ci.num_uniform_buffers = ubufs;
	return SDL_CreateGPUShader(gpu(), &ci);
}
static SDL_GPUShader *preload_shader(const char *entry, int fragment, int uniforms) {
	int depth = !strcmp(entry, "main0_depth");
	SDL_GPUShader *sh = builtin_shader(preload_msl, entry, !fragment ? vk_fullscreen_vert : depth ? vk_preload_depth_frag : vk_preload_stencil_frag,
		!fragment ? sizeof vk_fullscreen_vert : depth ? sizeof vk_preload_depth_frag : sizeof vk_preload_stencil_frag,
		fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX, fragment ? 1 : 0, (Uint32)uniforms);
	if (!sh) fprintf(stderr, "    gpu: preload shader %s: %s\n", entry, SDL_GetError());
	return sh;
}
/* the fragment shader of a colour-masked draw (get_pipeline's null_fs): no inputs, no outputs, no
 * work. MSL where the device takes it (compiled once, as preload_msl is), else the translator's empty
 * SPIR-V module (usse_spirv_null_fragment). 0 when neither could be made: the real program is used. */
static SDL_GPUShader *null_fragment_shader(void) {
	static SDL_GPUShader *sh; static int tried;
	if (tried) return sh;
	tried = 1;
	SDL_GPUShaderCreateInfo ci = {0}; ci.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
	SpirvModule m; memset(&m, 0, sizeof m);
	if (SDL_GetGPUShaderFormats(gpu()) & SDL_GPU_SHADERFORMAT_MSL) {
		static const char *null_msl = "#include <metal_stdlib>\nusing namespace metal;\nfragment void main0() {}\n";
		ci.code = (const Uint8 *)null_msl; ci.code_size = strlen(null_msl) + 1; ci.format = SDL_GPU_SHADERFORMAT_MSL; ci.entrypoint = "main0";
	} else {
		m = usse_spirv_null_fragment();
		if (!m.ok) return 0;
		ci.code = (const Uint8 *)m.words; ci.code_size = 4 * (size_t)m.nwords; ci.format = SDL_GPU_SHADERFORMAT_SPIRV; ci.entrypoint = "main";
	}
	sh = SDL_CreateGPUShader(gpu(), &ci);
	if (!sh) fprintf(stderr, "    gpu: null fragment shader: %s (colour-masked draws run their real program)\n", SDL_GetError());
	usse_spirv_free(&m);
	return sh;
}
static SDL_GPUGraphicsPipeline *preload_pipeline(int bit) {   /* -1: the depth pass; 0..7: the stencil-bit pass */
	static SDL_GPUGraphicsPipeline *pipes[9]; static SDL_GPUShader *vs, *fs_d, *fs_s; static int tried;
	if (pipes[bit + 1]) return pipes[bit + 1];
	if (!tried) { tried = 1; vs = preload_shader("main0", 0, 0); fs_d = preload_shader("main0_depth", 1, 0); fs_s = preload_shader("main0_stencil", 1, 1); }
	if (!vs || !fs_d || !fs_s) return 0;
	SDL_GPUGraphicsPipelineCreateInfo ci = {0};
	ci.vertex_shader = vs; ci.fragment_shader = bit < 0 ? fs_d : fs_s;
	ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	ci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE; ci.rasterizer_state.enable_depth_clip = false;
	ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
	SDL_GPUDepthStencilState dss = {0};
	if (bit < 0) { dss.enable_depth_test = true; dss.enable_depth_write = true; dss.compare_op = SDL_GPU_COMPAREOP_ALWAYS; }
	else {
		dss.enable_stencil_test = true;
		SDL_GPUStencilOpState sos = { SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_REPLACE, SDL_GPU_STENCILOP_KEEP, SDL_GPU_COMPAREOP_ALWAYS };
		dss.front_stencil_state = dss.back_stencil_state = sos; dss.compare_mask = 0xff; dss.write_mask = (Uint8)(1u << bit);
	}
	ci.depth_stencil_state = dss;
	ci.target_info.num_color_targets = 0; ci.target_info.has_depth_stencil_target = true; ci.target_info.depth_stencil_format = depth_format();
	pipes[bit + 1] = gfx_pipeline_create(gpu(), &ci);
	if (!pipes[bit + 1]) fprintf(stderr, "    gpu: preload pipeline %d: %s\n", bit, SDL_GetError());
	return pipes[bit + 1];
}
static void depth_preload_from_guest(DepthEntry *de, const GfxTarget *t) {
	uint32_t n = de->w * de->h;
	float *z = malloc(sizeof(float) * n); uint8_t *st = malloc(n);
	if (!z || !st) { oom_log("depth preload", sizeof(float) * n + n); free(z); free(st); return; }   /* Senran v36 */
	gfx_decode_depth_stencil(t, de->w, de->h, z, st);
	int stbits = 0; for (uint32_t i = 0; i < n; i++) stbits |= st[i];
	if (trace_sync()) fprintf(stderr, "gpu trace: depth preload %#x %ux%u (stencil bits %#x)\n", t->ds_data, de->w, de->h, stbits);
	uint32_t W = TSX(de, de->w), H = TSY(de, de->h);
	if (TSCALED(de)) {   /* render scale: each sample replicated over its block */
		float *zs = malloc(sizeof(float) * W * H); uint8_t *ss = malloc((size_t)W * H);
		if (!zs || !ss) { oom_log("depth preload scaled", sizeof(float) * W * H + (size_t)W * H); rscale_alloc_failed("depth preload buffer", W, H); free(zs); free(ss); free(z); free(st); return; }
		for (uint32_t y = 0; y < H; y++) for (uint32_t x = 0; x < W; x++) { uint32_t gy = y * 4 / de->sy, gx = x * 4 / de->sx; if (gy >= de->h) gy = de->h - 1; if (gx >= de->w) gx = de->w - 1; uint32_t i = gy * de->w + gx; zs[y * W + x] = z[i]; ss[y * W + x] = st[i]; }   /* quarter units: guest texel = texel*4/scale (1.5x rows alternate 1/2 texels a guest row; 0.5x each texel covers 2 guest rows) */
		free(z); free(st); z = zs; st = ss; n = W * H;
	}
	if (!de->pre_z) {
		SDL_GPUTextureCreateInfo zi = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = W, .height = H, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		de->pre_z = SDL_CreateGPUTexture(gpu(), &zi);
		SDL_GPUTextureCreateInfo si = zi; si.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM; de->pre_s = SDL_CreateGPUTexture(gpu(), &si);   /* (UNORM: SDL_GPU won't sample an integer format -- its debug mode stops there -- and the shaders scale it back) */
	}
	if (!de->pre_z || !de->pre_s) rscale_alloc_failed("depth preload texture", W, H);
	if (!de->pre_z || !de->pre_s || !preload_pipeline(-1)) { free(z); free(st); return; }
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
	if (!cmd) { free(z); free(st); return; }
	SDL_GPUTransferBufferCreateInfo xzi = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 4u * n }, xsi = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = n };
	SDL_GPUTransferBuffer *xz = SDL_CreateGPUTransferBuffer(gpu(), &xzi), *xs = SDL_CreateGPUTransferBuffer(gpu(), &xsi);
	void *mz = xz ? SDL_MapGPUTransferBuffer(gpu(), xz, false) : 0;
	void *ms = xs ? SDL_MapGPUTransferBuffer(gpu(), xs, false) : 0;
	if (!mz || !ms) {   /* a 6x preload is ~100 MB of transfer buffers: fail soft, never memcpy into a null map */
		rscale_alloc_failed("depth preload transfer", W, H);
		if (mz) SDL_UnmapGPUTransferBuffer(gpu(), xz);
		if (ms) SDL_UnmapGPUTransferBuffer(gpu(), xs);
		if (xz) SDL_ReleaseGPUTransferBuffer(gpu(), xz);
		if (xs) SDL_ReleaseGPUTransferBuffer(gpu(), xs);
		SDL_SubmitGPUCommandBuffer(cmd);   /* empty: nothing recorded yet */ free(z); free(st); return;
	}
	memcpy(mz, z, 4u * n); SDL_UnmapGPUTransferBuffer(gpu(), xz);
	memcpy(ms, st, n); SDL_UnmapGPUTransferBuffer(gpu(), xs);
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTextureTransferInfo srcz = { .transfer_buffer = xz, .pixels_per_row = W, .rows_per_layer = H }, srcs = { .transfer_buffer = xs, .pixels_per_row = W, .rows_per_layer = H };
	SDL_GPUTextureRegion dz = { .texture = de->pre_z, .w = W, .h = H, .d = 1 }, ds = { .texture = de->pre_s, .w = W, .h = H, .d = 1 };
	SDL_UploadToGPUTexture(cp, &srcz, &dz, false); SDL_UploadToGPUTexture(cp, &srcs, &ds, false);
	SDL_EndGPUCopyPass(cp);
	SDL_GPUViewport vp = { 0, 0, (float)W, (float)H, 0, 1 }; SDL_Rect sc = { 0, 0, (int)W, (int)H };
	/* pass 1: depth from the texture (the pass clears depth and stencil first: every pixel is rewritten) */
	SDL_GPUDepthStencilTargetInfo dti = { .texture = de->tex, .clear_depth = t->ds_background_depth, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
		.stencil_load_op = SDL_GPU_LOADOP_CLEAR, .stencil_store_op = SDL_GPU_STOREOP_STORE, .clear_stencil = 0 };
	SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, 0, 0, &dti);
	SDL_BindGPUGraphicsPipeline(rp, preload_pipeline(-1)); SDL_SetGPUViewport(rp, &vp); SDL_SetGPUScissor(rp, &sc);
	SDL_GPUTextureSamplerBinding tb = { de->pre_z, nearest_sampler() }; SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
	SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0); SDL_EndGPURenderPass(rp);
	/* passes 2..: each stencil bit any pixel has */
	for (int b = 0; b < 8; b++) {
		if (!(stbits & (1 << b)) || !preload_pipeline(b)) continue;
		SDL_GPUDepthStencilTargetInfo sti = { .texture = de->tex, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE, .stencil_load_op = SDL_GPU_LOADOP_LOAD, .stencil_store_op = SDL_GPU_STOREOP_STORE };
		rp = SDL_BeginGPURenderPass(cmd, 0, 0, &sti);
		SDL_BindGPUGraphicsPipeline(rp, preload_pipeline(b)); SDL_SetGPUViewport(rp, &vp); SDL_SetGPUScissor(rp, &sc);
		SDL_SetGPUStencilReference(rp, (Uint8)(1u << b));
		SDL_GPUTextureSamplerBinding sb = { de->pre_s, nearest_sampler() }; SDL_BindGPUFragmentSamplers(rp, 0, &sb, 1);
		uint32_t bit = 1u << b; SDL_PushGPUFragmentUniformData(cmd, 0, &bit, sizeof bit);
		SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0); SDL_EndGPURenderPass(rp);
	}
	SDL_SubmitGPUCommandBuffer(cmd);
	SDL_ReleaseGPUTransferBuffer(gpu(), xz); SDL_ReleaseGPUTransferBuffer(gpu(), xs);
	free(z); free(st);
}
static DepthEntry *scene_depth_entry;
static void apply_render_scale(int n);   /* below, with present */
/* a depth-only scene (no colour surface: Unit 13's cascaded shadow atlas, ~150 draws into a 1024x1024
 * D16 surface every frame) renders here like any other, into its depth texture, with this scratch
 * colour attachment for the render pass and pipelines. It is no guest surface (addr 0): never
 * uploaded, downloaded or viewed; outside targets[], so no lookup by address finds it. Handed to
 * the software path, the scene ran every shadow caster's vertex program on the CPU interpreter
 * (~70% of the render thread in level) and, once those scenes rasterised, its triangles too
 * (9 fps); the pass that samples the atlas reads the depth texture through a view (target_view). */
static TargetEntry scratch_entry;
static TargetEntry *scratch_target(const GfxTarget *t) {
	TargetEntry *e = &scratch_entry;
	uint8_t sx, sy; target_scale(t->width, t->height, &sx, &sy);
	if (!e->color || e->width != t->stride || e->height != t->height || e->sx != sx || e->sy != sy) {
		if (e->color) SDL_ReleaseGPUTexture(gpu(), e->color);
		memset(e, 0, sizeof *e); e->width = t->stride; e->height = t->height; e->kind = TK_U8; e->sx = sx; e->sy = sy;
		SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = kind_format(e->kind), .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
			.width = TSX(e, e->width), .height = TSY(e, e->height), .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		e->color = SDL_CreateGPUTexture(gpu(), &tci);
		if (!e->color) { rscale_alloc_failed("depth-only colour", TSX(e, e->width), TSY(e, e->height)); fprintf(stderr, "    gpu: depth-only scene %ux%u: %s\n", e->width, e->height, SDL_GetError()); return 0; }
	}
	e->used = ++target_clock; e->depth = 0;
	return e;
}
/* Render targets that share memory under another shape or format: on the console it is one surface,
 * so a scene starting on one sees what the other drew last. Here each is a GPU texture of its own,
 * and a target this cache met for the first time started from guest memory, which the GPU had never
 * written back. Uncharted with gamma on: its tonemap pass writes the final 720x408 image as an sRGB
 * surface (format 0x1000) and its bullet-tracer / climb-highlight pass draws over the same memory as
 * a linear one (format 0) -- two textures, and the second still held an old frame (seen in testing: the
 * opening cutscene flashed up under every tracer and ledge highlight, 2026-10-09).
 *
 * At a scene's start, each overlapping target whose GPU content is newer than this one's hands it
 * over, in write order:
 *  - the same surface under another format with the same bytes per pixel (addr, stride, height,
 *    layout and texel size equal): a GPU texture-to-texture copy -- the bytes are the guest's either
 *    way (sRGB and linear RGBA8 store the same bytes). No CPU round trip, render scale kept.
 *  - a different pixel size (Uncharted's 64-bit F32F32 G-buffer and its 32-bit final image share
 *    memory; each scene begins with a full-screen opaque pass): nothing. The other's bits read as this
 *    format are meaningless, and the round trip they cost -- the CPU waiting for the GPU to finish the
 *    frame so far, twice a frame, plus per-pixel float conversion both ways -- took Uncharted from a
 *    locked 60 to ~40 fps (2026-10-09, the first version of this did it for every pair).
 *  - anything else with the same pixel size (another stride or layout over the same bytes): down to
 *    guest memory and this one reloads from there, as before.
 * RECOMP_GPU_NO_ALIAS_SYNC=1: none of it; RECOMP_GPU_ALIAS_LOG=1: each hand-over logged. */
static uint32_t target_bytes(const TargetEntry *e) { GfxTarget t = target_entry_as_gfx(e); return (uint32_t)gfx_target_bpp(&t) * e->width * e->height; }
static int target_bpp_entry(const TargetEntry *e) { GfxTarget t = target_entry_as_gfx(e); return gfx_target_bpp(&t); }
static void target_alias_sync(TargetEntry *e) {
	static int off = -1, log = -1; if (off < 0) { off = getenv("RECOMP_GPU_NO_ALIAS_SYNC") != 0; log = getenv("RECOMP_GPU_ALIAS_LOG") != 0; }
	if (off || !e || !e->addr) return;
	uint32_t lo = e->addr, hi = e->addr + target_bytes(e);
	int bpp = target_bpp_entry(e);
	TargetEntry *list[MAXTARGET]; int n = 0;
	for (int i = 0; i < ntargets; i++) {
		TargetEntry *o = &targets[i];
		if (o == e || !o->addr || !o->color || !o->gpu_dirty) continue;
		uint32_t olo = o->addr, ohi = o->addr + target_bytes(o);
		if (!(olo < hi && ohi > lo && (e->cpu_dirty || o->gen > e->gen))) continue;
		if (target_bpp_entry(o) != bpp) {
			if (log) fprintf(stderr, "    alias skip: scene %#x fmt %#x %ux%u, %#x fmt %#x %ux%u has another pixel size\n", e->addr, e->format, e->width, e->height, o->addr, o->format, o->width, o->height);
			continue;
		}
		list[n++] = o;
	}
	if (!n) return;
	for (int a = 1; a < n; a++) for (int b = a; b > 0 && list[b - 1]->gen > list[b]->gen; b--) { TargetEntry *x = list[b]; list[b] = list[b - 1]; list[b - 1] = x; }
	int via_guest = 0;
	for (int k = 0; k < n; k++) {
		TargetEntry *o = list[k];
		int same = o->addr == e->addr && o->width == e->width && o->height == e->height && o->type == e->type && kind_bytes(o->kind) == kind_bytes(e->kind)
		        && (o->kind == e->kind || (o->kind != TK_F16RAW && e->kind != TK_F16RAW)) && e->color && o->sx == e->sx && o->sy == e->sy;
		if (log) fprintf(stderr, "    alias %s: scene %#x fmt %#x %ux%u <- %#x fmt %#x %ux%u (frame %llu)\n", same ? "copy" : "sync", e->addr, e->format, e->width, e->height,
		                 o->addr, o->format, o->width, o->height, (unsigned long long)gpu_frame_no);
		if (same) {   /* on the GPU: the whole texture, at the render scale */
			batch_flush("alias copy");   /* (returns at once when nothing is batched) */
			SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu()); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
			SDL_GPUTextureLocation src = { .texture = o->color }, dst = { .texture = e->color };
			SDL_CopyGPUTextureToTexture(cp, &src, &dst, TSX(e, e->width), TSY(e, e->height), 1, false);
			SDL_EndGPUCopyPass(cp); SDL_SubmitGPUCommandBuffer(cmd);
			e->cpu_dirty = 0; e->gpu_dirty = 1; e->gen = ++write_clock; via_guest = 0;
		} else { sync_why = "(another target over the same memory begins a scene)"; target_download_to_guest(o); via_guest = 1; }
	}
	if (via_guest) e->cpu_dirty = 1;   /* the last hand-over went through guest memory: reload from there before the first draw */
	e->alias_in = 1;
}
/* A draw that samples the part of its own scene's target it is drawing reads, on the Vita, that target as the scene
 * began: the hardware renders a scene tile by tile after the game has submitted all of it, and a tile reaches memory
 * only when the tile is done -- the pixels under a draw are, as a texture, whatever memory held before the scene. Read
 * as rendered so far (a view of the GPU texture, or a download of it), they were the scene's earlier draws.
 * Killzone's reprojection strip (the bottom 384x64 of its 384x192 target: draw 1 fills the target with a uniform
 * colour, draw 2 copies the previous frame's strip back in, draw 3 blends the new low-res scene into it and positions
 * its mesh by sampling it) copied draw 1's fill instead of last frame's strip every frame -- a flat marker colour
 * (0, 0, 0.5, 0.25) everywhere the new scene didn't land, the dark blue that its guns, metal and glass reflect (they
 * sample the strip's downscaled chain), flickering as the two halves of each frame alternated (2026-10-17).
 * Such a read takes the guest-memory path without the scene's own target downloaded: at the start of each scene on a
 * target seen read that way (TargetEntry.self_read), the target goes to guest memory once, and memory holds the scene's
 * starting pixels for all its draws. Reads of other parts of the target keep the target as rendered so far, as the
 * tile order makes them on the console for regions finished earlier (Killzone's bloom atlas reads its earlier levels
 * in the same scene). "The part it is drawing": the sampled surface and the draw's actual vertex extent overlap by at
 * least half of each. Requiring overlap in both directions distinguishes an in-place strip from a small level written
 * into a texture descriptor spanning a whole post-processing atlas. */
static int scene_snap;                               /* the current scene's starting pixels: 1 in guest memory, 2 in its GPU snapshot (target_snapshot) */
static int cur_wx0, cur_wy0, cur_wx1, cur_wy1;       /* the draw being recorded: its clip rect, target pixels */
static const GfxDraw *cur_bounds_draw;
static int cur_bounds_state, cur_bx0, cur_by0, cur_bx1, cur_by1;
/* The starting pixels on the GPU instead (RECOMP_GPU_SNAP=0|1; on by default with Vulkan, as RECOMP_GPU_TRANSFER): a copy of the target taken as
 * the scene begins, which those reads sample (target_view: a view or mip_view of the snapshot). The download made Killzone's
 * strip scene a fence wait on the GPU every frame, 4.3 ms on the RTX laptop. Anything that can only read the starting pixels
 * from guest memory gets the snapshot downloaded there once (snap_to_guest). */
static void target_sync_for_gpu(TargetEntry *e);   /* (below) */
static int gpu_vulkan(void);   /* (below) */
static int gpu_snap_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_GPU_SNAP"); v = e && *e ? *e != '0' : gpu_vulkan(); } return v; }
static int target_snapshot(TargetEntry *e) {
	static uint64_t snaps;
	target_sync_for_gpu(e);   /* (guest memory newer after a CPU write: up first, as a scene starting on it would) */
	if (!e->snap) {
		SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = kind_format(e->kind), .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
			.width = TSX(e, e->width), .height = TSY(e, e->height), .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		if (!(e->snap = SDL_CreateGPUTexture(gpu(), &tci))) { rscale_alloc_failed("snapshot target", TSX(e, e->width), TSY(e, e->height)); return 0; }   /* caller downloads to guest memory instead */
	}
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
	if (!cmd) return 0;
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTextureLocation from = { .texture = e->color }, to = { .texture = e->snap };
	SDL_CopyGPUTextureToTexture(cp, &from, &to, TSX(e, e->width), TSY(e, e->height), 1, false);
	SDL_EndGPUCopyPass(cp);
	SDL_SubmitGPUCommandBuffer(cmd);   /* (after the scenes that drew it, before this one's draws: both in submission order) */
	e->snap_gen = ++snaps | (1ull << 63);   /* (never a TargetEntry.gen: a view of the live target and one of a snapshot never pass for each other) */
	return 1;
}
static void snap_to_guest(TargetEntry *e) {   /* the guest-memory path needs the starting pixels there: the snapshot, downloaded (once a scene) */
	SDL_GPUTexture *c = e->color; e->color = e->snap; sync_why = "(scene start, for a read the GPU snapshot can't serve)"; target_download_to_guest(e); e->color = c;
	e->gpu_dirty = 1;   /* (the target itself has drawn on since) */
	scene_snap = 1;
}
static void current_write_bounds(int *x0, int *y0, int *x1, int *y1) {
	if (!cur_bounds_state) {
		static GfxBoundsJob *job;
		float b[6];
		cur_bx0 = cur_wx0; cur_by0 = cur_wy0; cur_bx1 = cur_wx1; cur_by1 = cur_wy1;
		int r = cur_bounds_draw && (job || (job = gfx_bounds_job_new())) ? gfx_bounds_prepare(job, cur_bounds_draw) : 0;
		if (r == 1) gfx_bounds_run(job);
		if (r && gfx_bounds_result(job, b)) {
			float px[2], py[2];
			for (int k = 0; k < 2; k++) {
				float nx = b[k], ny = b[2 + k];
				if (cur_bounds_draw->viewport_set && cur_bounds_draw->viewport_disabled) { px[k] = nx; py[k] = ny; }
				else if (cur_bounds_draw->viewport_set) {
					px[k] = cur_bounds_draw->vp_xoff + cur_bounds_draw->vp_xscale * nx;
					py[k] = cur_bounds_draw->vp_yoff + cur_bounds_draw->vp_yscale * ny;
				} else {
					uint32_t vw = scene_target.width && scene_target.width <= scene_entry->width ? scene_target.width : scene_entry->width;
					px[k] = (nx + 1) * 0.5f * (float)vw;
					py[k] = (1 - ny) * 0.5f * (float)scene_entry->height;
				}
			}
			float fx0 = floorf(fminf(px[0], px[1])) - 1, fx1 = ceilf(fmaxf(px[0], px[1])) + 1;
			float fy0 = floorf(fminf(py[0], py[1])) - 1, fy1 = ceilf(fmaxf(py[0], py[1])) + 1;
			if (fx0 < fx1 && fy0 < fy1) {
				if (fx0 > cur_bx0) cur_bx0 = (int)fx0; if (fy0 > cur_by0) cur_by0 = (int)fy0;
				if (fx1 < cur_bx1) cur_bx1 = (int)fx1; if (fy1 < cur_by1) cur_by1 = (int)fy1;
			}
		}
		cur_bounds_state = 1;
	}
	*x0 = cur_bx0; *y0 = cur_by0; *x1 = cur_bx1; *y1 = cur_by1;
}
enum { SCENE_READ_NONE, SCENE_READ_SNAPSHOT, SCENE_READ_LIVE };
static int scene_region_read(const GfxTexture *tex) {
	if (!scene_entry || scene_entry == &scratch_entry || !tex || !tex->data) return SCENE_READ_NONE;
	GfxTarget tg = target_entry_as_gfx(scene_entry);
	uint32_t bpp = (uint32_t)gfx_target_bpp(&tg), pitch = bpp * scene_entry->width;
	if (!bpp || !pitch || tex->data < scene_entry->addr || tex->data >= scene_entry->addr + pitch * scene_entry->height) return SCENE_READ_NONE;
	uint32_t off = tex->data - scene_entry->addr;
	int ty0 = (int)(off / pitch), tx0 = (int)((off % pitch) / bpp), tx1 = tx0 + tex->width, ty1 = ty0 + tex->height;
	int wx0, wy0, wx1, wy1; current_write_bounds(&wx0, &wy0, &wx1, &wy1);
	int ix0 = tx0 > wx0 ? tx0 : wx0, iy0 = ty0 > wy0 ? ty0 : wy0, ix1 = tx1 < wx1 ? tx1 : wx1, iy1 = ty1 < wy1 ? ty1 : wy1;
	if (ix1 <= ix0 || iy1 <= iy0) return SCENE_READ_LIVE;
	long inter = (long)(ix1 - ix0) * (iy1 - iy0);
	long warea = (long)(wx1 - wx0) * (wy1 - wy0), tarea = (long)(tx1 - tx0) * (ty1 - ty0);
	return warea > 0 && tarea > 0 && 2 * inter >= warea && 2 * inter >= tarea ? SCENE_READ_SNAPSHOT : SCENE_READ_LIVE;
}
/* ---- the HUD at its native shape on a wider aspect ratio (settings "hud_layout": edges | 16:9 | stretch). The game's camera
 * hook widens the 3D view k times (window_aspect_widen), but its 2D elements are still laid out for 960 x 544 and the wider
 * frame stretched them k times. A HUD draw -- in a scene whose target has been presented (the display buffer), of the kind
 * the game's RECOMP_HUD_DRAWS names (below), under 90% of the screen wide and tall (the full-screen composite and backgrounds stay as
 * they are: Uncharted's menus draw their backdrop as two full-height half-screen quads, which as HUD made one centred group
 * that took the whole menu with it, narrowed into the middle -- on an ultrawide, 2026-10-23; where it lands: its own
 * vertex program run on the CPU, gfx_draw_clip_bounds) -- gets a viewport k times
 * narrower, placed so one point keeps its place:
 * edges, the screen edge of its third (left/right elements keep their pixel distance from that edge, middle ones from the
 * centre: the minimap stays in its corner, the crosshair and subtitles centred); 16:9, the centre for all (the HUD as a
 * centred native-width frame). Its shape is then the game's own, in native pixels. A draw falling back to the software path
 * keeps the stretch. Off at the native aspect. */
static volatile uint32_t presented_ring[4], presented_n;
static int scene_hud;               /* this scene's target has been presented: its 2D draws are the HUD */
static int hud_mode_cur = 2;        /* 0 stretch, 1 16:9, 2 edges, 3 frame (every group about the centre: the whole 2D layer as one native-width frame -- a menu whose labels and text lines are several draws each, P4D): settings "hud_layout", read at each present */
static uint32_t n_hud_draws; static uint64_t t_hud;
static void hud_note_present(uint32_t base) {
	for (int i = 0; i < 4; i++) if (presented_ring[i] == base) goto mode;
	presented_ring[presented_n++ & 3] = base;
mode:;
	/* RECOMP_HUD_LAYOUT (a game's RUN_ENV): its default when the player hasn't chosen one -- "16:9" for a game whose 2D
	 * menus draw one label or text line in several draws, which "edges" would pull apart by thirds (P4D, 2026-11-08) */
	static const char *pack_def = (const char *)-1; if (pack_def == (const char *)-1) { pack_def = getenv("RECOMP_HUD_LAYOUT"); if (pack_def && !*pack_def) pack_def = 0; }
	char b[16]; settings_str("hud_layout", pack_def ? pack_def : "edges", b, sizeof b);
	hud_mode_cur = !strcmp(b, "stretch") ? 0 : !strcmp(b, "16:9") ? 1 : !strcmp(b, "frame") ? 3 : 2;
	/* v78 Senran: pack default frame wins over the old saved "edges" default -- edges
	 * anchors flipped with batch grouping (HP bar flicker/jump under Hor+); frame keeps
	 * the whole 2D layer one centred native-width frame, stable every frame. An explicit
	 * stretch/16:9 choice still wins. */
	if (pack_def && !strcmp(pack_def, "frame") && !strcmp(b, "edges")) hud_mode_cur = 3;
}
void gfx_gpu_hud_note_present(uint32_t base) { hud_note_present(base); }   /* gfxreplay: a one-frame capture presents after its scenes, so they are noted up front */
static int hud_scene(uint32_t addr) { for (int i = 0; i < 4; i++) if (addr && presented_ring[i] == addr) return 1; return 0; }
/* what drew into each displayed buffer since its last present (F5's frame history, gfx_gpu_present): draws recorded, those the
 * HUD layout took, those skipped while their pipeline built, those on the software path */
enum { DISP_DRAWS, DISP_HUD, DISP_SKIPPED, DISP_SOFT };
static struct { uint32_t base, n[4]; } disp_count[4];
/* and each scene into a displayed buffer, as it ends (F5's line: which thread drew how much into which buffer, in order --
 * Killzone's HUD flicker: at 60 fps its HUD scene went into the other frame's buffer, that buffer shown with the world
 * alone, 2026-11-01) */
typedef struct { uint32_t base; uint16_t draws; char th[14]; } SceneRec;
#define SCENE_RECS 8
static SceneRec scene_recs[SCENE_RECS]; static int scene_nrecs; static uint32_t scene_disp_draws;
static void disp_note(int what) {
	if (!scene_hud) return;
	if (what == DISP_DRAWS) scene_disp_draws++;
	const uint32_t a = scene_target.data; int k = 0;
	for (int i = 0; i < 4; i++) { if (disp_count[i].base == a) { k = i; goto hit; } if (!disp_count[i].base) k = i; }
	memset(&disp_count[k], 0, sizeof disp_count[k]); disp_count[k].base = a;
hit:
	disp_count[k].n[what]++;
}
/* RECOMP_HUD_DRAWS (a game's RUN_ENV): which draws of the presented scene are its HUD -- "2d" those whose every vertex has
 * w = 1, "scene" every draw that isn't full-screen, 3D ones too (Killzone: its minimap is a small tilted 3D map; the scene
 * holds nothing else after the composite); unset, none: a game whose 3D world draws straight into the display buffer would
 * have its world squeezed */
static int hud_draws(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_HUD_DRAWS"); v = !e ? 0 : !strcmp(e, "scene") ? 2 : !strcmp(e, "2d") ? 1 : 0; } return v; }
int gfx_gpu_hud_supported(void) { return hud_draws() != 0; }
/* v78: movie/cutscene frames present at the original ratio (window.c), so their 2D must
 * NOT be narrowed for Hor+ either. State refreshed at each present from the decoder's
 * last-picture frame; recording of the next frame reads it. */
static volatile int hud_movie_native;
extern uint64_t video_last_picture_frame __attribute__((weak));
extern uint64_t display_frames(void);
void window_aspect_set_movie_native(int on);
/* v79: Hor+ broader than 3D gameplay (Nelliel): menu/dialogue/background 2D stays
 * wide; only in-game HP + compass UI is narrowed to native shape; title screen
 * exactly as v78 (whole 2D layer native frame); cutscene/USM native 16:9.
 * b->hud classification is unchanged (alpha-scissor/fetch/mix exclusions keep
 * v78 behaviour -- no scanline rectangle); hud_native alone decides narrowing.
 * State changes only at present, with hysteresis counters, never per frame.
 * v80 (Nelliel: Hor+ for EVERYTHING, no exceptions, no glitch/flicker first):
 * RECOMP_HUD_NATIVE_ONLY=none -- hud_native_decide returns 0 first, so nothing
 * is ever narrowed (title/menu/dialogue/loading/HP/compass all wide); the
 * TITLE/GAME state machine does not run; a saved hud_layout (edges/16:9/
 * stretch/frame) cannot override it. b->hud classification stays constant
 * even during a movie and even for hud_layout=stretch, so the alpha-scissor /
 * fetch / mix exclusions keyed on b->hud never flip mid-cutscene. Only the
 * movie present itself stays native-ratio FIT (window.c, per frame slot). */
enum { HUDST_WIDE, HUDST_TITLE, HUDST_GAME };
static int hud_state = HUDST_TITLE;   /* boot -> logos (movie) -> title, as v78 */
static uint32_t fr_draws, fr_depth, fr_hud; static uint64_t fr_bits[2];
static uint64_t title_bits[2]; static int title_latched;
static int st_mismatch, st_game_in, st_game_out, st_title_in, st_movie_out;
/* 0 = exact v78, 1 = hp_compass (v79), 2 = none (v80: nothing narrowed) */
static int hud_native_only(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_HUD_NATIVE_ONLY"); v = e && !strcmp(e, "none") ? 2 : !(e && *e == '0'); } return v; }
static void hud_frame_note(const GfxDraw *d, int hud) {
	if (!scene_hud) return;
	fr_draws++; if (d->depth_write) fr_depth++;
	if (hud) { fr_hud++; uint64_t h = (uint64_t)d->vprog * 2654435761u ^ (uint64_t)d->fprog * 40503u; h ^= h >> 29; int bit = (int)(h & 127); fr_bits[bit >> 6] |= 1ull << (bit & 63); }
}
static int bits_diff(const uint64_t a[2], const uint64_t b[2]) { return __builtin_popcountll(a[0] ^ b[0]) + __builtin_popcountll(a[1] ^ b[1]); }
static void hud_state_set(int st, const char *why) {
	if (st == hud_state) return; hud_state = st; st_mismatch = st_game_in = st_game_out = st_title_in = 0;
	fprintf(stderr, "    aspect: hud state %s (%s) draws %u depth %u hud %u\n",
		st == HUDST_TITLE ? "title-native" : st == HUDST_GAME ? "gameplay hp/compass-native" : "wide", why, fr_draws, fr_depth, fr_hud);
}
static int hud_native_decide(const GfxDraw *d, const float b[4], int large) {
	if (hud_native_only() == 2) return 0;   /* v80 none: Hor+ everything, saved hud_layout never overrides */
	if (!hud_native_only() || hud_mode_cur != 3) return 1;   /* kill switch / explicit layout: exact v78 */
	if (hud_state == HUDST_TITLE) return 1;                  /* title exactly v78 */
	if (hud_state != HUDST_GAME || large || d->depth_func != 7) return 0;
	const float cx = 0.5f * (b[0] + b[1]), cy = 0.5f * (b[2] + b[3]);
	const int hp = cx > -1.05f && cx < -0.32f && cy > -1.05f && cy < -0.52f;        /* HP bar, bottom-left */
	const int compass = cx > -0.48f && cx < 0.48f && cy > 0.42f && cy < 1.05f;      /* compass, top-centre */
	return hp || compass;
}
static void hud_movie_update(void) {
	int pic = 0; uint64_t age = ~0ull, now = 0, last = 0;
	if (&video_last_picture_frame && video_last_picture_frame) {
		now = display_frames(); last = video_last_picture_frame;
		/* v80 flicker root cause (v79: 455 transitions): the decoder stamps
		 * last = display_frames()+1, so last is routinely now+1/+2 here; the old
		 * age = now+2>=last ? now-last : 0 underflowed unsigned to ~2^64 for
		 * last=now+1/+2, pic went false and the age>=240 fallback exited movie
		 * mode instantly, flapping every present. A future stamp is age 0. */
		age = last >= now ? 0 : now - last;
		pic = age < 15;   /* a picture decoded within ~0.5 s */
	}
	/* v79 hysteresis: v78 flapped movie<->Hor 108x in one session (single-frame
	 * Hor flashes inside USM, decode gaps >15 presents at 2-14 draws/frame).
	 * Enter native immediately on a picture; leave only when a real non-movie
	 * scene (>=30 presented draws) persists 3 presents, or after 240 presents
	 * with no picture (fallback). Transitions: a handful per cutscene. */
	int on = hud_movie_native;
	if (pic) { on = 1; st_movie_out = 0; }
	else if (on) {
		if (fr_draws >= 30) { if (++st_movie_out >= 3) on = 0; } else st_movie_out = 0;
		if (last && now > last + 240) on = 0;   /* v80: fallback only on a real old stamp, never an underflowed age */
	}
	if (on != hud_movie_native) { hud_movie_native = on; window_aspect_set_movie_native(on); st_movie_out = 0;
		fprintf(stderr, "    aspect: %s (draws %u now %llu last %llu age %llu)\n", on ? "movie native ratio (cutscene)" : "Hor+ gameplay ratio", fr_draws,
		        (unsigned long long)now, (unsigned long long)last, (unsigned long long)age);
		if (!on && fr_draws < 250 && hud_native_only() != 2) hud_state_set(HUDST_TITLE, "movie exit to title/menu-light"); }
	/* HUD state machine, once per present on the frame just presented */
	if (!hud_movie_native && hud_native_only() == 1 && hud_mode_cur == 3) {   /* v80 none: TITLE/GAME state machine never runs */
		if (!title_latched && fr_hud >= 10 && fr_draws < 250) { title_bits[0] = fr_bits[0]; title_bits[1] = fr_bits[1]; title_latched = 1;
			fprintf(stderr, "    aspect: title fingerprint latched (draws %u hud %u)\n", fr_draws, fr_hud); }
		const int gameish = fr_draws >= 250 && fr_depth >= 80;
		if (hud_state == HUDST_GAME) {
			if (fr_draws < 200) { if (++st_game_out >= 90) hud_state_set(HUDST_WIDE, "light scene 90 presents"); } else st_game_out = 0;
		} else if (gameish) { if (++st_game_in >= 5) hud_state_set(HUDST_GAME, "combat draws/depth"); }
		else st_game_in = 0;
		if (hud_state == HUDST_TITLE && title_latched && fr_hud >= 10 && fr_draws >= 30) {
			if (bits_diff(fr_bits, title_bits) > 4) { if (++st_mismatch >= 20) hud_state_set(HUDST_WIDE, "title fingerprint gone 20 presents"); }
			else st_mismatch = 0;
		} else if (hud_state == HUDST_WIDE && title_latched && fr_hud >= 10 && fr_draws < 250) {
			if (bits_diff(fr_bits, title_bits) <= 4) { if (++st_title_in >= 10) hud_state_set(HUDST_TITLE, "title fingerprint back"); }
			else st_title_in = 0;
		}
	}
	fr_draws = fr_depth = fr_hud = 0; fr_bits[0] = fr_bits[1] = 0;
}
/* v78 Hor+ cost: hud_classify ran CPU clip bounds for EVERY draw of the displayed scene
 * (pass_ms 28 ms at 400-700 draws in Nelliel's Hor log vs ~4 ms native). Prefilter +
 * per-vprog verdict cache: depth-writing draws are 3D; a vprog seen 8x with w != 1 and
 * never as HUD is 3D (models/particles) and skips bounds. Mixed programs keep checking. */
/* vc203: 4-way set-associative verdict cache. Direct-mapped collisions
 * reset a program's n3d streak, so an always-3D program sharing a slot
 * with a HUD/mixed program paid the CPU bounds run forever -- inside
 * the record tail the vc203 log could not attribute (bounds timer only
 * covers the blended/mix test, not hud_classify). */
typedef struct { uint32_t vprog; uint8_t state, n3d; } HudVEntry; /* state 1 = always-3D, 2 = mixed/HUD */
static HudVEntry hud_vcache[512][4];
static HudVEntry *hud_vcache_find(uint32_t vprog, int create) {
	HudVEntry *set = hud_vcache[(vprog * 2654435761u >> 23) & 511];
	for (int i = 0; i < 4; i++) if (set[i].vprog == vprog) return &set[i];
	if (!create) return 0;
	HudVEntry *e = &set[(vprog >> 9) & 3];
	for (int i = 0; i < 4; i++) if (!set[i].vprog) { e = &set[i]; break; }
	e->vprog = vprog; e->state = 0; e->n3d = 0;
	return e;
}
static int hud_classify(const GfxDraw *d, float out[4], int *large) {   /* 1: a HUD draw, its NDC extent in out */
	*large = 0;
	if (window_aspect_widen() < 1.01f || !hud_draws()) return 0;
	if (hud_native_only() != 2 && (!hud_mode_cur || hud_movie_native)) return 0;   /* v80 none: b->hud classification constant incl. movie/stretch (exclusions never flip) */
	if (hud_draws() == 1 && d->depth_write) return 0;   /* v78: opaque 3D writes depth; HUD/2D does not */
	HudVEntry *ve = hud_vcache_find(d->vprog, 0);
	if (ve && ve->state == 1) return 0;
	uint64_t t0 = us_now(); float b[6];
	static int hud_fast = -1; if (hud_fast < 0) { const char *e = getenv("RECOMP_HUD_BOUNDS_FAST"); hud_fast = !(e && *e == '0'); }
	int ok = hud_fast ? gfx_draw_clip_bounds_hud(d, 16, b, hud_draws() == 1) : gfx_draw_clip_bounds(d, 16, b);
	int is2d = ok == 1 && (hud_draws() == 2 || (b[4] > 0.999f && b[5] < 1.001f));
	/* v78: large/full-screen 2D (title logo/backdrop) is HUD too, marked large; hud_layout
	 * only narrows it in light scenes (title/menu), never gameplay flash/vignette. */
	int hud = is2d && b[3] - b[2] < 2.2f;
	*large = hud && (b[1] - b[0] >= 1.8f || b[3] - b[2] >= 1.8f);
	if (!ve) ve = hud_vcache_find(d->vprog, 1);
	if (hud) ve->state = 2;
	else if ((ok == 1 || ok == 2) && ve->state != 2 && ++ve->n3d >= 8) ve->state = 1;   /* ok==2: proven not-HUD early */
	t_hud += us_now() - t0;
	static int log = -1; if (log < 0) { const char *e = getenv("RECOMP_HUD_LOG"); log = e ? atoi(e) : 0; }   /* v14: =0 means off (presence alone used to log: 1.1M lines in the v13 Hor+ session) */
	if (log) fprintf(stderr, "    hud: vprog %#x %u verts %s x %.3f..%.3f y %.3f..%.3f w %.3f..%.3f\n", d->vprog, d->count, !ok ? "no bounds" : hud ? "HUD" : "not HUD", b[0], b[1], b[2], b[3], b[4], b[5]);
	if (hud) memcpy(out, b, 4 * sizeof(float));
	return hud;
}
/* ---- screen-space ambient occlusion (ssao.c) on a game's main 3D scene, named by its RUN_ENV: RECOMP_SSAO=<colour
 * format>:<vertex uniform buffer>:<float offset> -- the scene whose colour surface has that SceGxmColorFormat (gamma bits
 * aside), with a depth surface, at least 30 draws; its camera's projection matrix (column-major) at that float offset of
 * that vertex uniform buffer of its draws (a perspective one: P[2][3] = -1, P[3][3] = 0), with its viewport's z mapping, the
 * one most of the scene's draws use (ao_note_draw) -- read from the game every frame, so a field-of-view or widescreen hook
 * moves it too.
 * Killzone: 0x1000000 (its F16 HDR scene), buffer 1 (_ngp_view) at float 24: an infinite far plane, near 0.02. Applied at
 * the scene's end, before anything samples it. Off unless named, and with settings "ssao" 0. */
static struct { int parsed, on, ub, off; uint32_t fmt; } ao_spec;
static int ao_scene, ao_draws; static uint32_t n_ao;
static struct { SsaoCamera cam; int n; } ao_cand[4]; static int ao_ncand;   /* the scene's cameras by viewport z mapping, with how many draws use each */
static int ao_spec_ok(void) {
	if (!ao_spec.parsed) {
		ao_spec.parsed = 1; const char *e = getenv("RECOMP_SSAO"); unsigned f; int ub, off;
		if (e && sscanf(e, "%x:%d:%d", &f, &ub, &off) == 3 && ub >= 0 && ub < 14 && off >= 0) { ao_spec.on = 1; ao_spec.fmt = f; ao_spec.ub = ub; ao_spec.off = off; }
	}
	return ao_spec.on;
}
int gfx_gpu_ssao_supported(void) { return ao_spec_ok(); }
/* each draw with a perspective projection in the named buffer votes for its camera -- the projection and its viewport's
 * z mapping. The one most draws use is the world's: Killzone draws its first-person weapon with the same projection
 * squeezed into the front tenth of the depth range (z mapping 0.05/0.05, 6 draws, against the world's 0.5/0.5, ~170), and
 * the weapon comes first */
static void ao_note_draw(const GfxDraw *d) {
	ao_draws++;
	if (!d->vubuf[ao_spec.ub]) return;
	float P[16]; const uint32_t a = d->vubuf[ao_spec.ub] + 4u * (uint32_t)ao_spec.off;
	for (int i = 0; i < 16; i++) { uint32_t w = RD32(a + 4u * (uint32_t)i); memcpy(&P[i], &w, 4); }
	if (!(fabsf(P[11] + 1.0f) < 1e-4f) || P[15] != 0.0f || !(P[0] > 0) || !(P[5] > 0) || !isfinite(P[10]) || !isfinite(P[14]) || P[14] == 0.0f) return;
	const int vz = d->viewport_set && !d->viewport_disabled;
	const SsaoCamera c = { P[0], P[5], P[10], P[14], vz ? d->vp_zoff : 0.0f, vz && d->vp_zscale != 0.0f ? d->vp_zscale : 1.0f };
	for (int k = 0; k < ao_ncand; k++) if (ao_cand[k].cam.zoff == c.zoff && ao_cand[k].cam.zscale == c.zscale) { ao_cand[k].n++; return; }
	if (ao_ncand < 4) { ao_cand[ao_ncand].cam = c; ao_cand[ao_ncand].n = 1; ao_ncand++; }
}
static const SsaoCamera *ao_camera(void) {   /* the scene's world camera: the most-used z mapping's */
	int best = -1; for (int k = 0; k < ao_ncand; k++) if (best < 0 || ao_cand[k].n > ao_cand[best].n) best = k;
	if (best < 0) return 0;
	static int logn; if (getenv("RECOMP_SSAO_LOG") && logn++ < 10) for (int k = 0; k < ao_ncand; k++) fprintf(stderr, "    ssao camera%s: %d draws: P00 %g P11 %g P22 %g P32 %g, z %g + %g * z/w\n", k == best ? " (used)" : "", ao_cand[k].n,
		ao_cand[k].cam.p00, ao_cand[k].cam.p11, ao_cand[k].cam.p22, ao_cand[k].cam.p32, ao_cand[k].cam.zoff, ao_cand[k].cam.zscale);
	return &ao_cand[best].cam;
}
/* ---- motion vectors (RECOMP_MV=1; notes/motion-vectors.md, branch motion-vectors). The main 3D scene's opaque draws
 * that write depth are drawn a second time after each flush's own passes, into an RG16F target beside the scene's colour
 * target, depth-tested against the depth the scene left ("or equal", in the scene's own direction; no write): only the
 * visible surface writes, whatever order the draws came in and whatever an alpha test cut away. M0: the pass writes the
 * coverage marker (1, 1) (usse_spirv_motion_fragment); M1 writes the vectors. RECOMP_MV_DUMP: the motion target and
 * its colour target as the game queues a frame (mv_capture). */
/* M4: FSR 3.1 (fsr/fsr.c). Offered where the game's pack says it's verified (RECOMP_FSR_SUPPORTED, from RUN_ENV: the F10
 * menu's anti-aliasing choice, settings "fsr"); RECOMP_FSR=1 or =0 forces it either way. Decided once a frame
 * (fsr_update, at present: a menu change applies from the next frame); F4 flips it live until the setting changes. The
 * motion vectors run while it's on (or RECOMP_MV) */
int settings_int(const char *key, int def);
int gfx_gpu_fsr_supported(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_FSR_SUPPORTED"); v = e && *e && *e != '0'; } return v; }
static int fsr_wanted(void) {   /* the setting, or the environment's word */
	static int forced = -2; if (forced == -2) { const char *e = getenv("RECOMP_FSR"); forced = e && *e ? *e != '0' : -1; }
	return forced >= 0 ? forced : gfx_gpu_fsr_supported() && settings_int("fsr", 0) != 0;
}
static uint64_t mv_qframe;   /* frames the game has queued (gfx_gpu_frame_queued): the motion pass's frame count, kept on the thread that draws */
static int fsr_live, fsr_restart, fsr_wanted_last = -1;   /* (fsr_restart: back on, its history starts over) */
static int mv_on(void);
static void fsr_update(void) {
	const int w = fsr_wanted(), mv_was = fsr_wanted_last >= 0 && mv_on();
	if (w != fsr_wanted_last) { fsr_wanted_last = w; if (w != fsr_live) { fsr_live = w; if (w) fsr_restart = 1; } }
	if (!mv_was && mv_on() && mv_qframe < gpu_frame_no) mv_qframe = gpu_frame_no;   /* (the motion vectors start: their frame count from the presented frames', so frame windows mean the same frames) */
}
static int fsr_on(void) { if (fsr_wanted_last < 0) fsr_update(); return fsr_live; }
int gfx_gpu_fsr_active(void) { return fsr_on(); }   /* (post.c: no FXAA over FSR's frame) */
void gfx_gpu_fsr_toggle(void) {
	if (!gfx_gpu_fsr_supported() && !fsr_wanted()) return;
	const int mv_was = mv_on();
	fsr_live = !fsr_on(); if (fsr_live) fsr_restart = 1;
	if (!mv_was && mv_on() && mv_qframe < gpu_frame_no) mv_qframe = gpu_frame_no;
	extern void overlay_toast(const char *msg, double seconds);
	overlay_toast(fsr_live ? "FSR 3.1 anti-aliasing on" : "FSR 3.1 anti-aliasing off", 2.0);
	fprintf(stderr, "    fsr: %s (F4)\n", fsr_live ? "on" : "off");
}
static int mv_on(void) { static int env = -1; if (env < 0) env = getenv("RECOMP_MV") != 0; return env || fsr_on(); }
int gfx_gpu_mv_on(void) { return mv_on(); }
static int mv_scene;                                      /* the open scene gets a motion pass */
static TargetEntry *mv_best; static uint32_t mv_best_n;  /* this frame's target with the most motion draws (the dump's) */
/* M3 jitter (RECOMP_MV_JITTER=1, or =<phases>; 8 by default): each frame's main scene drawn a sub-pixel off, a Halton (2, 3)
 * point in (-0.5, 0.5) render pixels, cycling over the phases, so a temporal pass (FSR) gathers new samples every frame.
 * It moves the viewport, not the shaders (the shader archive's text stays as it is): every draw of a scene on the main (mv_main_entry)
 * colour target or on its depth buffer (a depth prepass stays aligned with the scene it feeds), the HUD at its native
 * shape excepted. The vectors leave it out: they come from clip positions, before the viewport */
static int mv_jitter_phases(void) {
	static int v = -2;
	if (v == -2) { const char *e = getenv("RECOMP_MV_JITTER"); v = e ? atoi(e) : -1; if (v == 1) v = 8; if (v < -1) v = 0; }   /* (-1: not asked for, FSR's) */
	if (v >= 0) return v;
	if (!fsr_on()) return 0;   /* (with FSR: on while it is, F4) */
	const int k = fsr_upscaling() ? rscale / 4 / fsr_render_scale() : 1; return 8 * k * k;   /* (FSR's 8 * (display / render)^2) */
}
static float halton(uint32_t i, uint32_t b) { float f = 1, r = 0; while (i) { f /= (float)b; r += f * (float)(i % b); i /= b; } return r; }
static void mv_jitter(uint64_t frame, float *jx, float *jy) {   /* the frame's offset in render pixels (x right, y down) */
	const int n = mv_jitter_phases(); if (n < 2) { *jx = *jy = 0; return; }
	const uint32_t i = (uint32_t)(frame % (uint64_t)n) + 1; *jx = halton(i, 2) - 0.5f; *jy = halton(i, 3) - 0.5f;
}
static int mv_jit_scene; static float mv_jx, mv_jy;   /* the open scene is jittered, by this much */
static const void *mv_main_entry, *mv_main_depth;   /* the main target: last frame's with the most motion draws (mv_best), and its depth buffer -- not every
                                                     * scene mv_is_main takes (Killzone's final composite into the display buffer is 960x544 with a depth flag: its HUD isn't jittered) */
static const void *mv_best_depth;   /* mv_best's depth buffer (its DepthEntry) */
/* FSR's colour: the frame's first other target drawn with the main depth buffer, else the main target -- the main target
 * itself in a forward renderer (Killzone), the lit image of a deferred one (Uncharted: its main target is the G-buffer,
 * F32, that the lighting reads; FSR over it scrambled the lighting). The first, not the last: Uncharted draws a one-draw
 * pass on its tone-mapped image with the main depth on some frames only (shooting), and FSR's colour flipped between the
 * two (a triple image). Last frame's; mv_lit_cur collects this frame's */
static const void *mv_lit, *mv_lit_cur;
/* the frame's scenes in order (mv_ord), and where the scenes on FSR's colour were: a deferred renderer draws its
 * transparent geometry (Uncharted's glass, its particles) in more scenes on the lit image after the composite, with a
 * scene between that reads the lit image (Uncharted's 360x204 one, for the glass to refract) -- FSR runs once the last
 * of them is done (a read from a scene past last frame's last lit scene, mv_lit_last_ord), the later ones are jittered
 * like the G-buffer (their geometry is depth-tested against its jittered depth: unjittered, the glass's edges
 * flickered), and the lit image is copied as the second of them begins (the reactive mask's opaque-only image) */
static int mv_ord, mv_lit_ord_cur, mv_lit_last_ord = 1 << 30, mv_lit_seen, mv_lit_index = -1;   /* (mv_lit_index: the open scene's place among this frame's scenes on mv_lit, -1 another) */
static uint32_t mv_votes_inv, mv_votes_fwd; static int mv_main_inverted;   /* the main scene's motion draws testing GREATER vs LESS this frame; last frame's verdict (FSR's inverted depth) */
/* RECOMP_MV_SCENES=<from>-<to> (frames queued): each scene's target, and the first draw of each that samples the main
 * colour target (directly or through a view) -- where in a game's frame a temporal pass (M4) goes */
static int mv_scene_log(void) {
	static long from = -2, to; if (from == -2) { const char *e = getenv("RECOMP_MV_SCENES"); from = -1; if (e && sscanf(e, "%ld-%ld", &from, &to) != 2) from = -1; }
	return from >= 0 && (long)mv_qframe >= from && (long)mv_qframe <= to;
}
static int mv_scene_no, mv_scene_said;   /* the open scene's number in the frame; it has said it samples the main target */
static char mv_scene_draws[4096]; static int mv_scene_nd;   /* (the main scene's draws in order: O opaque with motion, B blended, n neither -- where its transparent part begins) */
static uint32_t mv_jit_draws, mv_jit_scenes, mv_jit_depth_scenes;
static uint64_t n_mv_draws; static uint32_t n_mv_pipes;
static int mv_is_main(const GfxTarget *t, const TargetEntry *e) {   /* a depth buffer and a 16:9-ish colour target at least 640 wide */
	if (!t->depth || !e || e == &scratch_entry || !e->color) return 0;
	float a = (float)t->width / (float)(t->height ? t->height : 1);
	return t->width >= 640 && a > 1.5f && a < 2.0f;
}
static SDL_GPUTexture *mv_target(TargetEntry *e) {   /* (a size or render scale change makes a new TargetEntry: its motion target with it) */
	if (!e->mv) {
		SDL_GPUTextureCreateInfo ci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
			.width = TSX(e, e->width), .height = TSY(e, e->height), .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		e->mv = SDL_CreateGPUTexture(gpu(), &ci);
		if (!e->mv) { rscale_alloc_failed("motion target", ci.width, ci.height); static int said; if (!said++) fprintf(stderr, "    gpu mv: motion target %ux%u: %s\n", ci.width, ci.height, SDL_GetError()); }
	}
	return e->mv;
}
static SDL_GPUShader *mv_fragment_shader(void) {
	static SDL_GPUShader *sh; static int tried;
	if (tried) return sh;
	tried = 1;
	SDL_GPUShaderCreateInfo ci = {0}; ci.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
	SpirvModule m; memset(&m, 0, sizeof m);
	if (SDL_GetGPUShaderFormats(gpu()) & SDL_GPU_SHADERFORMAT_MSL) {
		static const char *msl = "#include <metal_stdlib>\nusing namespace metal;\nstruct In { float4 cur [[user(locn30)]]; float4 prev [[user(locn31)]]; };\n"
			"fragment float4 main0(In in [[stage_in]]) { float2 d = in.cur.xy / in.cur.w - in.prev.xy / in.prev.w; return float4(d * 0.5, 0.0, 0.0); }\n";
		ci.code = (const Uint8 *)msl; ci.code_size = strlen(msl) + 1; ci.format = SDL_GPU_SHADERFORMAT_MSL; ci.entrypoint = "main0";
	} else {
		m = usse_spirv_motion_fragment();
		if (!m.ok) return 0;
		ci.code = (const Uint8 *)m.words; ci.code_size = 4 * (size_t)m.nwords; ci.format = SDL_GPU_SHADERFORMAT_SPIRV; ci.entrypoint = "main";
	}
	sh = SDL_CreateGPUShader(gpu(), &ci);
	if (!sh) fprintf(stderr, "    gpu mv: motion fragment shader: %s\n", SDL_GetError());
	usse_spirv_free(&m);
	return sh;
}
/* a draw's pipeline for the motion pass: its own vertex shader, cull mode and depth bias, the motion fragment shader,
 * the depth test as its own but "or equal", no depth write, the RG16F target */
static SDL_GPUGraphicsPipeline *mv_pipeline(PipeEntry *pe) {
	if (pe->mv_pipe || pe->mv_tried) return pe->mv_pipe;
	pe->mv_tried = 1;
	const ShaderEntry *vs = pe->mv_vse; SDL_GPUShader *fs = mv_fragment_shader();
	if (vs && shader_pending(vs)) { pe->mv_tried = 0; return 0; }   /* (its build is still running: a later flush) */
	if (!vs || !vs->shader || !fs) return 0;
	SDL_GPUColorTargetDescription ctd = { .format = SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT };
	SDL_GPUGraphicsPipelineCreateInfo ci = {0};
	ci.vertex_shader = vs->shader; ci.fragment_shader = fs; ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; ci.rasterizer_state.cull_mode = (SDL_GPUCullMode)pe->cull_sdl;
	ci.rasterizer_state.front_face = GXM_FRONT_FACE; ci.rasterizer_state.enable_depth_clip = false;
	if (pe->dbf || pe->dbu) { ci.rasterizer_state.enable_depth_bias = true; ci.rasterizer_state.depth_bias_constant_factor = (float)pe->dbu; ci.rasterizer_state.depth_bias_slope_factor = (float)(pe->dbf * pe->dbs); }
	SDL_GPUCompareOp op = conv_cmp(pe->depth_func);
	op = op == SDL_GPU_COMPAREOP_GREATER || op == SDL_GPU_COMPAREOP_GREATER_OR_EQUAL ? SDL_GPU_COMPAREOP_GREATER_OR_EQUAL
	   : op == SDL_GPU_COMPAREOP_LESS || op == SDL_GPU_COMPAREOP_LESS_OR_EQUAL ? SDL_GPU_COMPAREOP_LESS_OR_EQUAL : SDL_GPU_COMPAREOP_EQUAL;
	ci.depth_stencil_state.enable_depth_test = true; ci.depth_stencil_state.enable_depth_write = false; ci.depth_stencil_state.compare_op = op;
	/* a little toward the camera: the motion variant is another shader, and Metal's fast math can round its depth a step away
	 * from the draw's own -- enough to fail "or equal" (skinned characters' long programs did) and leave the vectors of what
	 * the earlier passes drew behind them. RECOMP_MV_DEPTH_BIAS=<steps> (default below) */
	{ static float steps = -1; if (steps < 0) { const char *e = getenv("RECOMP_MV_DEPTH_BIAS"); steps = e ? (float)atof(e) : 8; }   /* (8: Killzone's soldier came through; 0 off) */
	  if (steps > 0) { const float toward = op == SDL_GPU_COMPAREOP_GREATER_OR_EQUAL ? steps : -steps;
	    ci.rasterizer_state.enable_depth_bias = true; ci.rasterizer_state.depth_bias_constant_factor += toward; } }
	ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
	ci.target_info.color_target_descriptions = &ctd; ci.target_info.num_color_targets = 1;
	ci.target_info.has_depth_stencil_target = true; ci.target_info.depth_stencil_format = depth_format();
	pe->mv_pipe = gfx_pipeline_create(gpu(), &ci);
	if (pe->mv_pipe) n_mv_pipes++; else { static int said; if (!said++) fprintf(stderr, "    gpu mv: motion pipeline: %s\n", SDL_GetError()); }
	return pe->mv_pipe;
}
/* the previous frame's SA of the same draw: draws keyed by their vertex program, streams, indices, count and primitive.
 * Equal keys (one mesh drawn at many places: Killzone's blossom clusters, Uncharted's temple rocks) pair with the previous
 * frame's record of that key whose SA is nearest, each taken once, over the whole group: by order alone, one culled or re-sorted copy shifted every later one onto its neighbour's matrices
 * (RECOMP_MV_MATCH=order: the n'th to the n'th, as before), and a search 32 either side of its own place missed copies
 * the game had re-sorted further (Uncharted's climbing wall: rocks got another rock's vectors, 300 px, and FSR pulled
 * their history from there: they flickered). Unmatched (a first frame, a new object): this frame's, no motion. The LDST
 * pointer words stay this frame's (M2 points them at the previous windows) */
#define MV_TAB 8192
typedef struct { uint64_t key; uint32_t sa[256]; int taken, n; } MvRec;   /* n: a key's first record: its draws this frame */
static MvRec *mv_tab[2]; static int mv_cur; static uint32_t mv_matched, mv_unmatched, mv_windowed, mv_posed, mv_moved;   /* windowed: motion draws whose vertex program reads LDST windows (bones in memory: M2); moved: matched off their own occurrence */
static uint64_t mv_draw_key(const GfxDraw *d) {
	uint64_t h = 0xcbf29ce484222325ull;
	#define MVMIX(x) (h = (h ^ (uint64_t)(x)) * 0x100000001b3ull)
	MVMIX(d->vprog); MVMIX(d->indices); MVMIX(d->count); MVMIX(d->prim); MVMIX(d->nstream);
	for (int i = 0; i < d->nstream && i < 16; i++) MVMIX(d->stream[i]);
	#undef MVMIX
	return h | 1;
}
static uint64_t mv_occ_key(uint64_t k, int occ) { return occ ? (k ^ 0x9E3779B97F4A7C15ull * (uint64_t)occ) | 1 : k; }   /* (the n'th draw of a key in a frame) */
static MvRec *mv_slot(MvRec *t, uint64_t key, int add) {
	for (uint32_t i = (uint32_t)(key >> 17) % MV_TAB, n = 0; n < MV_TAB; i = (i + 1) % MV_TAB, n++) {
		if (t[i].key == key) return &t[i];
		if (!t[i].key) { if (add) { t[i].key = key; return &t[i]; } return 0; }
	}
	return 0;
}
static float mv_sa_dist(const uint32_t *a, const uint32_t *b, float stop) {   /* how far apart two SAs are, word by word as floats (early out past stop) */
	float d = 0;
	for (int i = 0; i < 256 && d < stop; i++) {
		if (a[i] == b[i]) continue;
		float x, y; memcpy(&x, &a[i], 4); memcpy(&y, &b[i], 4);
		float t = fabsf(x - y); d += t == t && t < 1e3f ? t : 1e3f;   /* (pointer words, NaNs: a large step, not infinity) */
	}
	return d;
}
static int mv_match_time(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_MV_MATCH_TIME") != 0; return v; }   /* (the matching's CPU time a frame, logged) */
static double mv_match_ns; static uint32_t mv_match_n;
/* this frame's SA of the draw recorded, and the previous frame's of the same draw returned (0: unmatched) */
static const uint32_t *mv_match(const GfxDraw *d, const uint32_t *sa) {
	static int by_order = -1; if (by_order < 0) { const char *e = getenv("RECOMP_MV_MATCH"); by_order = e && !strcmp(e, "order"); }
	if (!mv_tab[0]) { mv_tab[0] = calloc(MV_TAB, sizeof(MvRec)); mv_tab[1] = calloc(MV_TAB, sizeof(MvRec)); }
	if (!mv_tab[0] || !mv_tab[1]) return 0;
	struct timespec t0; if (mv_match_time()) clock_gettime(CLOCK_MONOTONIC, &t0);
	MvRec *cur = mv_tab[mv_cur], *prev = mv_tab[mv_cur ^ 1];
	const uint64_t k = mv_draw_key(d);
	MvRec *r0 = mv_slot(cur, k, 0); int occ = 0;
	if (r0) occ = r0->n++; else if ((r0 = mv_slot(cur, k, 1))) r0->n = 1;
	MvRec *r = occ ? mv_slot(cur, mv_occ_key(k, occ), 1) : r0;
	if (r) { memcpy(r->sa, sa, sizeof r->sa); r->taken = 0; }
	const MvRec *p0 = mv_slot(prev, k, 0); const int np = p0 ? p0->n : 0;
	MvRec *p = 0;
	if (by_order) p = occ < np ? mv_slot(prev, mv_occ_key(k, occ), 0) : 0;
	else {
		MvRec *own = occ < np ? mv_slot(prev, mv_occ_key(k, occ), 0) : 0;
		float best = own && !own->taken ? mv_sa_dist(sa, own->sa, INFINITY) : INFINITY; p = own && !own->taken ? own : 0;   /* (its own place first: a tight early out) */
		for (int o = 0; best > 0 && o < np; o++) {
			MvRec *q = o == occ ? 0 : mv_slot(prev, mv_occ_key(k, o), 0);
			if (!q || q->taken) continue;
			const float dd = mv_sa_dist(sa, q->sa, best);
			if (dd < best) { best = dd; p = q; }
		}
		if (p) { p->taken = 1; if (p != own) mv_moved++; }
	}
	if (p) mv_matched++; else mv_unmatched++;
	if (mv_match_time()) { struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1); mv_match_ns += (t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec); mv_match_n++; }
	return p ? p->sa : 0;
}
/* M2: a motion draw's LDST windows (bone palettes) as they were when it drew, by guest address, once per address a frame:
 * the next frame's motion pass places the snapshots in the LDST ring beside that frame's windows, and its previous-frame
 * uniform block points its pointer words at them -- a skinned character's previous pose, not only its previous placement */
#define MV_WINS 64
typedef struct { uint32_t base; uint8_t *data; } MvWin;
static MvWin mv_win[2][MV_WINS]; static int mv_nwin[2];
static const uint8_t *mv_win_find(int t, uint32_t base) { for (int i = 0; i < mv_nwin[t]; i++) if (mv_win[t][i].base == base) return mv_win[t][i].data; return 0; }
static void mv_win_snap(uint32_t base) {
	const int t = mv_cur;
	if (mv_win_find(t, base) || mv_nwin[t] >= MV_WINS) return;
	MvWin *w = &mv_win[t][mv_nwin[t]];
	if (!w->data && !(w->data = malloc(USSE_LDST_WINDOW))) return;
	w->base = base; memcpy(w->data, G(base), USSE_LDST_WINDOW); mv_nwin[t]++;
}
static void mv_frame_end(void) {   /* this frame's records become the previous frame's */
	if (mv_match_time() && mv_match_n) fprintf(stderr, "    mv match: %u draws, %.3f ms\n", mv_match_n, mv_match_ns / 1e6);
	mv_match_ns = 0; mv_match_n = 0;
	if (!mv_tab[0]) return;
	mv_cur ^= 1; mv_nwin[mv_cur] = 0;   /* (the snapshots' buffers kept for reuse) */
	for (int i = 0; i < MV_TAB; i++) mv_tab[mv_cur][i].key = 0;
}
static float half_to_float(uint16_t h) {
	uint32_t e = (h >> 10) & 0x1f, m = h & 0x3ff; float v = e == 0 ? ldexpf((float)m, -24) : e == 31 ? (m ? NAN : INFINITY) : ldexpf((float)(m | 0x400), (int)e - 25);
	return h & 0x8000 ? -v : v;
}
static void *mv_download(SDL_GPUTexture *t, uint32_t w, uint32_t h, uint32_t bpp) {   /* a texture's texels, malloc'd (0: failed) */
	SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = bpp * w * h };
	SDL_GPUTransferBuffer *xb = SDL_CreateGPUTransferBuffer(gpu(), &xci);
	if (!xb) return 0;
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu()); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTextureRegion src = { .texture = t, .w = w, .h = h, .d = 1 };
	SDL_GPUTextureTransferInfo dst = { .transfer_buffer = xb, .pixels_per_row = w, .rows_per_layer = h };
	SDL_DownloadFromGPUTexture(cp, &src, &dst); SDL_EndGPUCopyPass(cp);
	SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd); SDL_WaitForGPUFences(gpu(), true, &f, 1); SDL_ReleaseGPUFence(gpu(), f);
	void *out = 0; const void *px = SDL_MapGPUTransferBuffer(gpu(), xb, false);
	if (px && (out = malloc((size_t)bpp * w * h))) memcpy(out, px, (size_t)bpp * w * h);
	if (px) SDL_UnmapGPUTransferBuffer(gpu(), xb);
	SDL_ReleaseGPUTransferBuffer(gpu(), xb);
	return out;
}
/* RECOMP_MV_DUMP=<path with %u>: the frame's motion target and the colour target it belongs to, as the game queued the
 * frame (both under one frame number, nothing of the next frame drawn yet): <path> (x to red, y to green around grey:
 * grey = no motion or not covered; RECOMP_MV_DUMP_GAIN), <path>.raw (width, height, then the RG16F pairs) and
 * <path>.color.ppm (8-bit targets as they are, float ones clamped to 0..1). Every RECOMP_MV_DUMP_EVERY'th frame
 * (30), RECOMP_MV_DUMP_FROM/_TO a window, all counted in frames queued */
static void mv_capture(TargetEntry *e, uint64_t f) {
	static const char *dump = (const char *)1; static int every = 30; static float gain = 8;
	static long from = 0, to = -1;
	if (dump == (const char *)1) { dump = getenv("RECOMP_MV_DUMP"); const char *v = getenv("RECOMP_MV_DUMP_EVERY"); if (v && atoi(v) > 0) every = atoi(v); v = getenv("RECOMP_MV_DUMP_GAIN"); if (v && atof(v) > 0) gain = (float)atof(v);
		if ((v = getenv("RECOMP_MV_DUMP_FROM"))) from = atol(v); if ((v = getenv("RECOMP_MV_DUMP_TO"))) to = atol(v); }
	if (!dump || !e || !e->mv || !e->color || f % (uint64_t)every || (long)f < from || (to >= 0 && (long)f > to)) return;
	batch_flush("motion capture");
	const uint32_t w = TSX(e, e->width), h = TSY(e, e->height);
	char path[512]; snprintf(path, sizeof path, dump, (unsigned)f);
	uint16_t *mv = mv_download(e->mv, w, h, 4);
	if (mv) {
		FILE *fo = fopen(path, "wb");
		if (fo) {
			fprintf(fo, "P6\n%u %u\n255\n", w, h);
			for (uint32_t i = 0; i < w * h; i++) {
				float x = half_to_float(mv[2 * i]), y = half_to_float(mv[2 * i + 1]);
				uint8_t c[3] = { (uint8_t)fminf(255, fmaxf(0, 127.5f + 127.5f * x * gain)), (uint8_t)fminf(255, fmaxf(0, 127.5f + 127.5f * y * gain)), 128 };
				fwrite(c, 1, 3, fo);
			}
			fclose(fo);
		}
		char rp[530]; snprintf(rp, sizeof rp, "%s.raw", path); FILE *fr = fopen(rp, "wb");
		if (fr) { uint32_t wh[2] = { w, h }; fwrite(wh, 4, 2, fr); fwrite(mv, 4, (size_t)w * h, fr); fclose(fr); }
		free(mv);
	}
	if (mv_jitter_phases() >= 2) {   /* <path>.jitter: the frame's offset in render pixels, x right and y down */
		float jx, jy; mv_jitter(f, &jx, &jy); char jp[530]; snprintf(jp, sizeof jp, "%s.jitter", path); FILE *fj = fopen(jp, "w");
		if (fj) { fprintf(fj, "%.6f %.6f\n", jx, jy); fclose(fj); }
	}
	const uint32_t bpp = kind_bytes(e->kind);   /* (the colour as the GPU holds it: RGBA8, RGBA16F, R11G11B10, R32G32 or RGBA32F) */
	uint8_t *px = mv_download(e->color, w, h, bpp);
	char cp[530]; snprintf(cp, sizeof cp, "%s.color.ppm", path); FILE *fc = px ? fopen(cp, "wb") : 0;
	if (fc) {
		fprintf(fc, "P6\n%u %u\n255\n", w, h);
		for (uint32_t i = 0; i < w * h; i++) {
			const uint8_t *q = px + (size_t)bpp * i; float v[3] = { 0, 0, 0 }; uint8_t c[3];
			if (e->kind == TK_U8 || e->kind == TK_U8S) { memcpy(c, q, 3); fwrite(c, 1, 3, fc); continue; }
			if (e->kind == TK_F16 || e->kind == TK_F16RAW) for (int k = 0; k < 3; k++) { uint16_t hv; memcpy(&hv, q + 2 * k, 2); v[k] = half_to_float(hv); }
			else if (e->kind == TK_HDR10) {   /* R11G11B10_UFLOAT: 6- and 5-bit mantissas over 5-bit exponents */
				uint32_t x; memcpy(&x, q, 4); const uint32_t f[3] = { x & 0x7ff, (x >> 11) & 0x7ff, x >> 22 }; const int mb[3] = { 6, 6, 5 };
				for (int k = 0; k < 3; k++) { uint32_t m = f[k] & ((1u << mb[k]) - 1), ex = f[k] >> mb[k]; v[k] = ex ? ldexpf(1.0f + (float)m / (float)(1u << mb[k]), (int)ex - 15) : ldexpf((float)m / (float)(1u << mb[k]), -14); }
			} else for (int k = 0; k < 3 && 4 * k < (int)bpp; k++) memcpy(&v[k], q + 4 * k, 4);   /* (F32: R32G32's blue reads 0) */
			for (int k = 0; k < 3; k++) c[k] = (uint8_t)(v[k] != v[k] ? 0 : fminf(255, fmaxf(0, 255 * v[k] + 0.5f)));
			fwrite(c, 1, 3, fc);
		}
		fclose(fc);
	}
	free(px);
}
/* M4: FSR 3.1 as temporal anti-aliasing (RECOMP_FSR=1, which turns the motion vectors and the jitter on), on the main
 * target once a frame, when the first draw outside the main scene samples it -- in Killzone the final composite, after
 * every 3D pass and before the HUD (RECOMP_MV_SCENES): the anti-aliased frame replaces the target's, and its views follow */
static uint64_t fsr_frame = ~0ull; static uint32_t n_fsr, n_fsr_cuts; static double t_fsr_ms, t_fsr_empty_ms;   /* (t_fsr_empty_ms: an empty command buffer's round trip, the timing's own share) */
static uint32_t fsr_matched, fsr_unmatched;
/* FSR's opaque-only image (its reactive mask, fsr.c): the main target's colour copied before the first draw after its
 * opaque ones -- Killzone's puddles, glows and particles, which blend in the shader (FRAGCOLOR) after its 158 opaque
 * draws. The mask marks what they changed: FSR leans on the current frame there instead of a history that smeared them */
static SDL_GPUTexture *fsr_opaque; static uint32_t fsr_opaque_w, fsr_opaque_h; static int fsr_opaque_kind = -1; static uint64_t fsr_opaque_frame;
static SDL_GPUTexture *fsr_opaque_for(const TargetEntry *e) {
	const uint32_t w = TSX(e, e->width), h = TSY(e, e->height);
	if (fsr_opaque && fsr_opaque_w == w && fsr_opaque_h == h && fsr_opaque_kind == e->kind) return fsr_opaque;
	if (fsr_opaque) SDL_ReleaseGPUTexture(gpu(), fsr_opaque);
	SDL_GPUTextureCreateInfo ci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = kind_format(e->kind), .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
		.width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
	fsr_opaque = SDL_CreateGPUTexture(gpu(), &ci); fsr_opaque_w = w; fsr_opaque_h = h; fsr_opaque_kind = e->kind;
	if (!fsr_opaque) rscale_alloc_failed("FSR opaque target", w, h);
	return fsr_opaque;
}
static int fsr_reactive(float *threshold, float *value) {   /* RECOMP_FSR_REACTIVE=<threshold>,<value> (0.2,0.9: the SDK sample's), =0 no mask */
	static int on = -1; static float t = 0.2f, v = 0.9f;
	if (on < 0) { const char *e = getenv("RECOMP_FSR_REACTIVE"); on = !(e && !strcmp(e, "0")); if (e && on) sscanf(e, "%f,%f", &t, &v); }
	*threshold = t; *value = v; return on;
}   /* this frame's motion draws in the main target matched to last frame's, and not (a cut: most unmatched) */
static void fsr_run(TargetEntry *e) {
	if (fsr_frame == mv_qframe) return;   /* (once a frame) */
	const DepthEntry *de = mv_main_depth; TargetEntry *mt = (TargetEntry *)mv_main_entry;   /* (e: the colour, mv_lit; mt: the main target, its vectors) */
	const int lit = e != mt;
	const char *skip = !mt || mt->mv_frame != mv_qframe + 1 ? "its main scene didn't draw this frame" : !mt->mv || !e->color ? "no motion or colour texture" : !de || !de->tex ? "no depth texture"
	                 : lit && (TSX(e, e->width) != TSX(mt, mt->width) || TSY(e, e->height) != TSY(mt, mt->height)) ? "the lit image isn't the main target's size"
	                 : lit && e->drawn_frame != gpu_frame_no + 1 ? "the lit image wasn't drawn this frame" : 0;   /* (a multisampled surface's msx/msy are its layout in guest memory: the texture is the target's size) */
	if (skip) { static uint64_t said = ~0ull; if (said != mv_qframe && getenv("RECOMP_FSR_DUMP")) { said = mv_qframe; fprintf(stderr, "    fsr: frame %llu: not run: %s\n", (unsigned long long)mv_qframe, skip); } return; }
	fsr_frame = mv_qframe;
	batch_flush("fsr");
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu()); if (!cmd) return;
	static uint64_t last_ns; const uint64_t now = SDL_GetTicksNS(); const float ms = last_ns ? (float)(now - last_ns) / 1e6f : 16.7f; last_ns = now;
	float jx, jy; mv_jitter(mv_qframe, &jx, &jy);
	static float sharp = -2; if (sharp == -2) { const char *v = getenv("RECOMP_FSR_SHARPNESS"); sharp = v ? (float)atof(v) : -1.0f; }   /* (RCAS, 0-1; below 0, the default, off: the present's CAS -- the menu's Sharpening -- sharpens the final frame, once) */
	float rt = 0, rv = 0;
	static const TargetEntry *fsr_last_color; const int recolor = fsr_last_color && fsr_last_color != e; fsr_last_color = e;   /* (another colour target than last time: its history isn't this one's) */
	const int cut = recolor || fsr_matched + fsr_unmatched >= 16 && fsr_unmatched * 2 > fsr_matched + fsr_unmatched;   /* (a camera cut or a new place: no history worth blending) */
	n_fsr_cuts += cut;
	TargetEntry *dest = e;   /* (anti-aliasing alone: the frame back into the target it was drawn in) */
	uint8_t dsx, dsy; target_scale(e->width, e->height, &dsx, &dsy);
	if (!lit && (dsx != e->sx || dsy != e->sy)) {   /* upscaling (a forward renderer's: the lit image of a deferred one isn't drawn at the internal scale): the same address's entry at the render scale */
		GfxTarget tg = target_entry_as_gfx(e);
		if (!(dest = get_target_at(&tg, dsx, dsy))) return;
	}
	const FsrFrame f = { .color = e->color, .depth = de->tex, .motion = mt->mv, .rw = TSX(e, e->width), .rh = TSY(e, e->height), .dest = dest->color, .dw = TSX(dest, dest->width), .dh = TSY(dest, dest->height),
		.jitter_x = jx, .jitter_y = jy, .frame_ms = ms, .hdr = e->kind != TK_U8 && e->kind != TK_U8S, .inverted = mv_main_inverted, .reset = cut || fsr_restart, .sharpness = sharp,
		.opaque = fsr_opaque_frame == mv_qframe + 1 && fsr_reactive(&rt, &rv) ? fsr_opaque : 0,   /* (forward: before the transparent draws; deferred: before the scenes after the composite) */ .reactive_threshold = rt, .reactive_value = rv };
	fsr_restart = 0;
	static int timing = -1; if (timing < 0) timing = getenv("RECOMP_FSR_TIME") != 0;   /* (the GPU drained first, then FSR alone timed: a measurement, it stalls the frame) */
	uint64_t t0 = 0;
	if (timing) for (int k = 0; k < 2; k++) {   /* (once to drain the GPU, once more to time an empty round trip) */
		t0 = SDL_GetTicksNS(); SDL_GPUCommandBuffer *c0 = SDL_AcquireGPUCommandBuffer(gpu()); SDL_GPUFence *f0 = c0 ? SDL_SubmitGPUCommandBufferAndAcquireFence(c0) : 0; if (f0) { SDL_WaitForGPUFences(gpu(), true, &f0, 1); SDL_ReleaseGPUFence(gpu(), f0); }
		if (k) t_fsr_empty_ms += (double)(SDL_GetTicksNS() - t0) / 1e6;
		t0 = SDL_GetTicksNS();
	}
	static const char *dump = (const char *)1; static long from, to;   /* RECOMP_FSR_DUMP=<prefix with %u>, RECOMP_FSR_DUMP_FROM/_TO (frames queued): fsr_dump's files */
	if (dump == (const char *)1) { dump = getenv("RECOMP_FSR_DUMP"); const char *v; from = (v = getenv("RECOMP_FSR_DUMP_FROM")) ? atol(v) : 0; to = (v = getenv("RECOMP_FSR_DUMP_TO")) ? atol(v) : -1; }
	const int dumping = dump && (long)mv_qframe >= from && (to < 0 || (long)mv_qframe <= to);
	fsr_keep_input(dumping);
	const int ok = fsr_dispatch(gpu(), &cmd, &f);
	if (dumping) {
		SDL_GPUFence *fe = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd); SDL_WaitForGPUFences(gpu(), true, &fe, 1); SDL_ReleaseGPUFence(gpu(), fe);
		char prefix[512]; snprintf(prefix, sizeof prefix, dump, (unsigned)mv_qframe); if (ok) fsr_dump(gpu(), prefix);
		fprintf(stderr, "    fsr: frame %llu: %ux%u -> %ux%u %s, depth %s, jitter %.3f %.3f\n", (unsigned long long)mv_qframe, f.rw, f.rh, f.dw, f.dh, f.hdr ? "HDR" : "LDR", f.inverted ? "inverted" : "forward", jx, jy);
	} else if (timing) { SDL_GPUFence *fe = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd); if (fe) { SDL_WaitForGPUFences(gpu(), true, &fe, 1); SDL_ReleaseGPUFence(gpu(), fe); } t_fsr_ms += (double)(SDL_GetTicksNS() - t0) / 1e6; }
	else SDL_SubmitGPUCommandBuffer(cmd);
	if (ok) { dest->gen = ++write_clock; dest->gpu_dirty = 1; dest->cpu_dirty = 0; dest->used = ++target_clock; n_fsr++; }   /* (the newest over the address: what samples it next gets FSR's frame) */
}
/* the game queued its frame for display (gxm_sony.c's observer through gfx_frame_queued, on the thread that drew it): the
 * motion vectors' frame boundary. Not present: the game draws the next frame's first scenes before the display queue's
 * thread flips the last one, and those draws would match against the wrong frame and clear a motion target mid-frame.
 * The frame's capture (RECOMP_MV_DUMP), a line of counts every 300 frames, then this frame's records become the previous */
static const char *fsr_time_str(void) { static char b[800]; b[0] = 0; if (n_fsr && t_fsr_ms > 0) { const char *p = fsr_profile(); snprintf(b, sizeof b, "; %.2f ms each, of which an empty round trip %.2f%s%s", t_fsr_ms / n_fsr, t_fsr_empty_ms / n_fsr, *p ? "; by pass: " : "", p); } return b; }
void gfx_gpu_frame_queued(void) {
	if (!mv_on()) return;
	TargetEntry *e = mv_best;
	mv_capture(e, mv_qframe);
	if (mv_qframe % 300 == 0) {
		fprintf(stderr, "    gpu mv: frame %llu: %llu motion draws so far, %u pipelines, this frame's target %ux%u (%u draws); matched %u (%u to another occurrence of their key), unmatched %u, reading LDST windows %u (%u with their previous pose); jittered %u draws in %u scenes (%u of them on the main depth only); FSR ran %u times (%u of them reset as cuts%s) since the last line\n",
		        (unsigned long long)mv_qframe, (unsigned long long)n_mv_draws, n_mv_pipes, e ? TSX(e, e->width) : 0, e ? TSY(e, e->height) : 0, mv_best_n, mv_matched, mv_moved, mv_unmatched, mv_windowed, mv_posed, mv_jit_draws, mv_jit_scenes, mv_jit_depth_scenes, n_fsr, n_fsr_cuts, fsr_time_str());
		mv_matched = mv_moved = mv_unmatched = mv_windowed = mv_posed = 0; mv_jit_draws = mv_jit_scenes = mv_jit_depth_scenes = 0; n_fsr = n_fsr_cuts = 0; t_fsr_ms = t_fsr_empty_ms = 0;
	}
	mv_main_entry = mv_best; mv_main_depth = mv_best ? mv_best_depth : 0;   /* (next frame's main target: jitter, the scene log) */
	mv_lit = mv_lit_cur ? mv_lit_cur : mv_best; mv_lit_cur = 0; fsr_forward = !mv_best || mv_lit == mv_best;   /* (FSR's colour next frame) */
	mv_lit_last_ord = mv_lit_ord_cur ? mv_lit_ord_cur : 1 << 30; mv_lit_ord_cur = 0; mv_ord = 0; mv_lit_seen = 0;
	if (mv_best) { fsr_lo.addr = mv_best->addr; fsr_lo.w = mv_best->width; fsr_lo.h = mv_best->height; }   /* (FSR upscaling: drawn at the internal scale from the next frame) */
	fsr_matched = fsr_unmatched = 0;
	if (mv_votes_inv + mv_votes_fwd) mv_main_inverted = mv_votes_inv > mv_votes_fwd; mv_votes_inv = mv_votes_fwd = 0;
	mv_best = 0; mv_best_n = 0;
	mv_frame_end(); mv_qframe++;
}
void gfx_gpu_begin_scene(const GfxTarget *t) {
	if (serial_gap_on()) sg_scene_begin(&serial_gap, plat_now_us());
	/* vc215-fix: tanpa bind_serial++ di sini (lihat komentar memo di
	 * atas); get_target/depth_entry_for di bawah menaikkan serial
	 * hanya bila entri benar-benar dibuat/diubah strukturnya. */
	scene_open = 1; scene_thread = pthread_self();
	if (pass_count_on()) pc_scene_begin(&pass_count);
	scene_trace_addr = scene_trace_draw = 0;
	gfx_soft_use_interp();   /* the CPU fallback and check reference run the real shaders */
	render_scale_init();
	/* a requested render scale (F2) applies here, between scenes: present comes from the display
	 * thread while the render thread may already have the next frame's first scene open (both games
	 * begin it before the flip), and dropping every surface there left that scene drawing into a
	 * released target */
	{ int req = __atomic_exchange_n(&rscale_req, 0, __ATOMIC_RELAXED); if (req && req != rscale && gpu()) { batch_flush("render scale change"); apply_render_scale(req); }
	  else if (gpu() && want_rscale_x(rscale) != rscale_x) { batch_flush("aspect change"); apply_render_scale(rscale); } }   /* the aspect ratio setting moved: the targets' width with it */
	{ int a = aniso_want(); if (a != aniso_cur && gpu()) {   /* the anisotropy setting (first scene, or changed): samplers rebuilt */
		if (aniso_cur >= 0) { batch_flush("anisotropy change"); for (int i = 0; i < ntextures; i++) tex_release_samplers(&textures[i]); views_release_samplers(); }
		aniso_cur = a; } }
	if (!gpu()) {   /* no device (creation failed, or several replays racing for one): every scene renders on the software path -- say so once, a silent switch mis-measured GPU parity for an afternoon */
		static int said; if (!said) { said = 1; fprintf(stderr, "gpu: no GPU device -- rendering on the software path\n"); }
		scene_soft = 1;   /* so gfx_gpu_end_scene ends it: left 0, the scene was never flushed and a RECOMP_REPLAY_DRAWS dump of it lacked every draw (gfxbisect.py's software side read 6.92% for Shovel Knight's 0.00) */
		gfx_soft_begin_scene(t); return;
	}
	batch_flush("scene begun without an end");   /* normally empty: gfx_gpu_end_scene flushed (targets and depth surfaces may be evicted below) */
	vis_complete(0);   /* visibility counters the GPU has finished: into guest memory */
	scene_target = *t;
	{
		const uint32_t a = trace_addr();
		const uint64_t end = (uint64_t)t->data + (uint64_t)gfx_target_bpp(t) * t->stride * t->height;
		scene_trace_addr = a && t->data && t->data <= a && a < end;
		if (scene_trace_addr) fprintf(stderr, "gpu trace addr: frame %llu begins target %#x fmt %#x %ux%u stride %u over %#x\n",
			(unsigned long long)gpu_frame_no, t->data, t->format, t->width, t->height, t->stride, a);
	}
	scene_hud = hud_scene(t->data); scene_disp_draws = 0;
	static int no_depth_only = -1; if (no_depth_only < 0) no_depth_only = getenv("RECOMP_GPU_NO_DEPTH_ONLY") != 0;   /* RECOMP_GPU_NO_DEPTH_ONLY=1: depth-only scenes on the software path, as before */
	scene_entry = t->data ? get_target(t) : t->depth && t->ds_data && t->width && !no_depth_only ? scratch_target(t) : 0;
	scene_first_draw = 1;
	scene_soft = !scene_entry;
	scene_depth_entry = 0;
	scene_sx = scene_entry ? scene_entry->sx : rscale_x; scene_sy = scene_entry ? scene_entry->sy : rscale;   /* (the target's own scale: target_scale) */
	if (scene_soft) { gfx_soft_begin_scene(t); return; }   /* gfx_gpu_draw hands every draw of this scene to the software path */
	scene_entry->alias_in = 0;
	if (scene_entry != &scratch_entry) target_alias_sync(scene_entry);
	if (scene_entry->drawn_frame != gpu_frame_no + 1) { scene_entry->prev_drawn_frame = scene_entry->drawn_frame; scene_entry->drawn_frame = gpu_frame_no + 1; }   /* (+1: 0 = never) */
	scene_snap = 0;
	if (scene_entry != &scratch_entry && scene_entry->self_read) {   /* (same_region_read) */
		if (gpu_snap_on() && scene_entry->gpu_dirty && target_snapshot(scene_entry)) scene_snap = 2;
		else { if (scene_entry->gpu_dirty) { sync_why = "(scene start: read in its own scene)"; target_download_to_guest(scene_entry); } scene_snap = 1; }
	}
	scene_entry->depth = scene_entry->own_depth;   /* (never a texture a previous scene borrowed from the depth table: it may be gone) */
	if (t->depth) {   /* the depth/stencil buffer by its own address, shared between the scenes that use it */
		int fresh = 0; DepthEntry *de = depth_entry_for(t, scene_entry->sx, scene_entry->sy, &fresh);
		if (de && de->tex) {
			scene_depth_entry = de; scene_entry->depth = de->tex;
			if (t->ds_data && t->ds_force_load) {
				static int no_preload = -1; if (no_preload < 0) no_preload = getenv("RECOMP_GPU_NO_DEPTH_PRELOAD") != 0;
				/* force-load: the surface as it stands -- on the GPU if a GPU scene wrote it last, else from guest memory */
				if ((fresh || !de->gpu_newer) && !no_preload) { depth_preload_from_guest(de, t); de->gen = de->zgen = ++write_clock; }
			}
			/* (no force-load: the first draw's render pass clears it to the background values, as before) */
		}
	}
	if (scene_entry == &scratch_entry && !scene_depth_entry) { scene_entry = 0; scene_soft = 1; gfx_soft_begin_scene(t); }   /* a depth-only scene is its depth texture */
	ao_draws = ao_ncand = 0;
	ao_scene = ao_spec_ok() && scene_entry && scene_entry != &scratch_entry && scene_depth_entry && (t->format & ~0x3000u) == ao_spec.fmt && ssao_enabled();   /* (ambient occlusion, above) */
	mv_scene = mv_on() && scene_depth_entry && mv_is_main(t, scene_entry);   /* (motion vectors, above) */
	if (mv_scene_log()) {
		static uint64_t f = ~0ull; if (f != mv_qframe) { f = mv_qframe; mv_scene_no = 0; }
		mv_scene_said = 0; mv_scene_nd = 0;
		fprintf(stderr, "    mv scenes: frame %llu scene %d: target %#x %ux%u fmt %#x kind %d, depth %#x%s%s\n", (unsigned long long)mv_qframe, mv_scene_no++, t->data, t->width, t->height, t->format,
		        scene_entry ? scene_entry->kind : -1, t->depth ? t->ds_data : 0, (const void *)scene_entry == mv_main_entry ? " MAIN" : mv_scene ? " (motion pass)" : "",
		        (const void *)scene_entry != mv_main_entry && scene_depth_entry && (const void *)scene_depth_entry == mv_main_depth ? " (main depth)" : "");
	}
	if (mv_on() && !mv_lit_cur && scene_depth_entry && mv_main_depth && (const void *)scene_depth_entry == mv_main_depth && (const void *)scene_entry != mv_main_entry && scene_entry && scene_entry->color) mv_lit_cur = scene_entry;
	mv_ord++; mv_lit_index = -1;
	if (scene_entry && (const void *)scene_entry == mv_lit) { mv_lit_index = mv_lit_seen++; mv_lit_ord_cur = mv_ord; }
	/* the jitter: the main target's scenes, and those on its depth buffer -- unless that's a deferred renderer's lighting
	 * (mv_lit isn't the main target): its full-screen passes, moved, would read the G-buffer a sub-pixel off */
	mv_jit_scene = mv_jitter_phases() >= 2 && mv_on() && scene_depth_entry && ((const void *)scene_entry == mv_main_entry || ((const void *)scene_depth_entry == mv_main_depth && (!mv_lit || mv_lit == mv_main_entry || mv_lit_index >= 1)));   /* (a deferred renderer's lit-image scenes after the composite: its transparent geometry) */
	if (mv_jit_scene) { mv_jitter(mv_qframe, &mv_jx, &mv_jy); mv_jit_scenes++; if ((const void *)scene_entry != mv_main_entry) mv_jit_depth_scenes++; }
}
/* a deferred renderer's composite (mv_lit's first scene, unjittered above) also draws meshes again over the G-buffer's
 * depth, most tested EQUAL: Uncharted's second pass for foliage, glass, skin. Unmoved over the jittered depth, the test
 * passed on a different scatter of pixels each frame, so with FSR on those surfaces showed in part and flickered. They
 * take the frame's jitter: a mesh (more than a quad) tested EQUAL, or tested otherwise without reading the G-buffer.
 * The light volumes read it at their own pixel and stay put: moved, they lit it a sub-pixel off (foliage flickered 5x) */
static int composite_mesh(const GfxDraw *d, const PipeEntry *pipe) {
	static int on = -1; if (on < 0) { const char *e = getenv("RECOMP_MV_COMPOSITE"); on = !(e && *e == '0'); }   /* (=0: not, for an A/B) */
	if (!(on && mv_lit && mv_lit != mv_main_entry && (const void *)scene_entry == mv_lit && mv_lit_index == 0 && mv_main_entry
	      && (const void *)scene_depth_entry == mv_main_depth && mv_jitter_phases() >= 2 && mv_on())) return 0;
	if (!pipe->has_depth || d->count <= 6 || d->depth_func == 0 || d->depth_func == 7) return 0;   /* (NEVER, ALWAYS: no test) */
	if (d->depth_func == 2) return 1;
	const TargetEntry *m = (const TargetEntry *)mv_main_entry; const uint32_t lo = m->addr, hi = lo + target_bytes(m);
	for (int u = 0; u < 16; u++) if (d->tex[u].data >= lo && d->tex[u].data < hi) return 0;
	return 1;
}
/* guest memory [addr, addr+len) was written behind the GPU's back (gfxreplay restoring a capture's
 * memory records at a scene's start; a game writing into a surface with the CPU): the overlapping
 * colour targets re-upload from guest memory before their next GPU use, and the overlapping
 * depth/stencil surfaces preload from it again -- what gfx_soft.c sees by reading memory directly */
/* ---- CPU readback. A small render target no GPU draw ever samples is one the game reads with the
 * CPU: Unit 13 and Uncharted reduce the HDR frame to a 32x32 F32 luminance target (Unit 13 cycles
 * three, 4 KB apart, reading each a few frames later) and compute the tonemap exposure from it on the
 * CPU. The GPU backend leaves a target on the GPU until something on the host side reads it, so the
 * game read whatever guest memory last held there -- its exposure followed stale or never-written
 * luminance: Uncharted's surfaces far too dark, Unit 13 blown out with bloom at times (the software
 * path, writing guest memory itself, never had this). At the end of such a target's scene its texels
 * are copied down without waiting (its own command buffer and fence) and written to guest memory at
 * the next present, or before a guest write over them -- by then the GPU has long finished that scene.
 * A small FLOAT target is read back even when GPU draws sample it too: Uncharted's hold-it-to-the-light
 * parchments accumulate how much light each point of the paper got in a 160x120 F32 target the GPU
 * ping-pongs (so it is sampled) and the CPU counts its lit texels for the "% complete" (fn_813bdbfa) --
 * with it left out the symbols showed through the paper and the percentage never moved (2026-10-13). A
 * landed copy never marks the target CPU-written: the GPU's stays the one draws use.
 * RECOMP_GPU_READBACK_MAX=pixels (default 32768, 0 = off): the largest target treated this way. */
typedef struct { TargetEntry *e; GfxTarget t; int kind; uint64_t gen; SDL_GPUTransferBuffer *xb; SDL_GPUFence *fence; uint64_t frame; int pinned; } Readback;   /* frame: gpu_frame_no when enqueued; pinned: the presenting thread holds the fence for a wait outside the lock (gfx_gpu_readbacks_due) */
#define MAXREADBACK 16
static Readback readbacks[MAXREADBACK]; static int nreadbacks;
static SDL_GPUFence *parked[MAXREADBACK]; static int nparked;   /* fences of pinned readbacks another thread completed: the presenting thread releases them at its present, after its wait */
static uint32_t n_readbacks;   /* RECOMP_GPU_STATS: this frame's */
static void readback_complete(Readback *r) {
	{ uint64_t t0 = us_now(); SDL_WaitForGPUFences(gpu(), true, &r->fence, 1); t_readback_wait += us_now() - t0; n_readback_waits++; }
	if (r->pinned) { if (nparked < MAXREADBACK) parked[nparked++] = r->fence; }   /* (never freed under a lock-free waiter; at most MAXREADBACK can be pinned between presents) */
	else SDL_ReleaseGPUFence(gpu(), r->fence);
	uint32_t npx = r->t.stride * r->t.height;
	const int raw = target_raw_f16(r->kind, &r->t) || ((r->kind == TK_U8 || r->kind == TK_U8S) && r->t.stride == r->t.width && gfx_target_plain_rgba8(&r->t));   /* (target_raw_ok: the bytes as they are) */
	const uint32_t gbytes = (uint32_t)gfx_target_bpp(&r->t) * npx;
	float *f = raw ? 0 : malloc(16u * npx);
	if (!raw && !f) oom_log("readback floats", 16u * npx);   /* Senran v36: guest write skipped below, no deref */
	const uint8_t *map = SDL_MapGPUTransferBuffer(gpu(), r->xb, false);
	if (map) {
		if (raw) {
			gwatch_write_begin(r->t.data, gbytes);
			if (target_raw_f16(r->kind, &r->t)) gfx_encode_target_raw(&r->t, map); else memcpy(G(r->t.data), map, gbytes);
			gwatch_write_end(r->t.data, gbytes);
		}
		else if (f) texels_to_floats(r->kind, map, f, npx);
		SDL_UnmapGPUTransferBuffer(gpu(), r->xb);
	}
	SDL_ReleaseGPUTransferBuffer(gpu(), r->xb);
	if (map) {
		if (!raw && f) { gwatch_write_begin(r->t.data, gbytes); gfx_encode_target_f32(&r->t, f); gwatch_write_end(r->t.data, gbytes); }
		textures_invalidate(r->t.data, r->t.data + gbytes);
		if (r->e->addr == r->t.data && r->e->gen == r->gen) r->e->gpu_dirty = 0;   /* (still the same target, nothing drawn into it since) */
		if (trace_sync()) fprintf(stderr, "gpu trace: readback of target %#x %ux%u written to guest memory\n", r->t.data, r->t.stride, r->t.height);
	}
	free(f);
}
static void readbacks_complete(uint32_t lo, uint32_t hi) {   /* the pending ones over [lo, hi) (all: 0, ~0u) */
	int k = 0;
	for (int i = 0; i < nreadbacks; i++) {
		Readback *r = &readbacks[i]; uint32_t rhi = r->t.data + (uint32_t)gfx_target_bpp(&r->t) * r->t.stride * r->t.height;
		if (r->t.data < hi && rhi > lo) readback_complete(r); else readbacks[k++] = *r;
	}
	nreadbacks = k;
}
/* At present: the pending readbacks land if the GPU has finished them (a fence query, no wait), or are made
 * to land once they are RECOMP_GPU_READBACK_AGE presents old (default 1: the previous frame's; 2 was measured
 * too, see the end of this comment) -- never a wait on the current frame's GPU work. Waiting for them all here, as before, held the display thread (and through the renderer
 * lock the render thread, already recording the next frame) until the GPU had finished the scene that drew
 * them: 5-19 ms a frame at 60 fps on Unit 13's 32x32 exposure target (the hitch log's "readback waits").
 * Forcing those one present old (RECOMP_GPU_READBACK_AGE=1, the rule before) still waited 8.6-15.3 ms a
 * frame at render scale 3, where the GPU runs about a frame behind the CPU: the readback of frame N is
 * queued behind the rest of N's scenes, and present N+1 comes before the GPU reaches them. Two presents
 * later it has long finished. The exposure value reaches guest memory a present later than it did -- within
 * the latency the console's own GPU has, and the game smooths it over frames. A guest write over the
 * target (gfx_gpu_guest_writing) and a re-enqueue of the same target (readback_enqueue) still land the
 * pending one first, whatever its age. RECOMP_GPU_READBACK_WAIT=1: wait for all at present, as before.
 * Two presents of age (RECOMP_GPU_READBACK_AGE=2) let the CPU run two frames ahead of a GPU that is the
 * bottleneck (render scale 3), and the frames came out bimodal -- bursts of 16.7 ms frames, then 30-45 ms
 * stalls with nothing drawn: Unit 13 at 3x, 74 frames over 25 ms per 300 instead of 5-6, 1% low 66 ms instead
 * of 47-50, at the same fps (integration, 2026-10-09). One present of age keeps the queue one frame deep and
 * the frames even, and the wait for it happens off the renderer lock below, which is what mattered. */
static int readback_age(void) { static int v = -1; if (v < 0) { const char *a = getenv("RECOMP_GPU_READBACK_AGE"); v = a && *a && atoi(a) > 0 ? atoi(a) : 1; } return v; }
static int readback_wait_all(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_GPU_READBACK_WAIT") != 0; return v; }
static int readback_due(const Readback *r) { return readback_wait_all() || r->frame + (uint64_t)readback_age() <= gpu_frame_no; }   /* present makes it land whether or not the GPU is done */
/* The wait itself belongs outside the renderer lock. Even two presents old, a readback is still running at render
 * scale 3: the GPU is the bottleneck there (23 ms a frame against a 16.7 ms vblank) and the forced landing is what
 * paces the CPU to it, so the wait is as long as the GPU is behind, every frame -- 10-15 ms -- and under the lock
 * it held the render thread (10% of it in the mutex) and was counted twice in the "render" metric. gfx_dispatch.c's
 * gfx_present takes the lock just to collect the due fences here (_due), waits for them with the lock released
 * (_wait; the render thread keeps recording the next frame), then presents under the lock, where they land with no
 * wait left. A pinned readback -- one whose fence the presenting thread holds for that wait -- is never released by
 * anyone else: readback_complete parks the fence (parked[]) and the presenting thread releases it at its present,
 * after its wait on it is over. One presenting thread at a time (the display queue thread; gfxreplay's main thread).
 * The pre-wait's time is folded into the hitch log's readback waits at the present. Measured at render scale 3
 * (Unit 13, headless): the render thread's mutex wait 13.5% -> 2.4%, the "render" metric 34-40 -> 12-18 ms, fps
 * unchanged (GPU-bound). The price of two presents of allowed lag, in that GPU-bound regime: a synchronous
 * download (a shot, a CPU write over a GPU target) waits for two frames of queued GPU work instead of one -- the
 * headless run's shot frames went 30 -> 54 ms; RECOMP_GPU_READBACK_AGE=1 keeps the queue one frame deep. */
static uint64_t prewait_us; static uint32_t prewait_n;
int gfx_gpu_readbacks_due(void **fences, int max) {
	if (!gpu()) return 0;
	int n = 0;
	for (int i = 0; i < nreadbacks && n < max; i++) { Readback *r = &readbacks[i]; if (readback_due(r) && !SDL_QueryGPUFence(gpu(), r->fence)) { r->pinned = 1; fences[n++] = r->fence; } }
	return n;
}
void gfx_gpu_readbacks_wait(void **fences, int n) {
	if (!gpu() || n <= 0) return;
	uint64_t t0 = us_now(); SDL_WaitForGPUFences(gpu(), true, (SDL_GPUFence **)fences, (uint32_t)n); prewait_us += us_now() - t0; prewait_n++;
}
static void readbacks_complete_at_present(void) {
	for (int i = 0; i < nparked; i++) SDL_ReleaseGPUFence(gpu(), parked[i]);   /* this thread's wait on them is over */
	nparked = 0;
	t_readback_wait += prewait_us; n_readback_waits += prewait_n; prewait_us = 0; prewait_n = 0;
	int k = 0;
	for (int i = 0; i < nreadbacks; i++) {
		Readback *r = &readbacks[i]; int land = r->pinned || readback_due(r) || SDL_QueryGPUFence(gpu(), r->fence);
		r->pinned = 0;   /* (released by readback_complete below, not parked: the wait is over) */
		if (land) readback_complete(r); else readbacks[k++] = *r;
	}
	nreadbacks = k;
}
/* The read watch: which GPU-only targets does the game read on the CPU? Killzone measures its scene's brightness from a few
 * texels of its 384x512 post-processing atlas -- a target its own draws sample, which the rule below never read back: guest
 * memory held a stale image, the auto-exposure opened to its maximum (17.3, where the console's is ~1.5) and every scene came
 * out washed white (2026-10-19). So after each scene a target the rule leaves on the GPU has its whole guest pages made
 * inaccessible (gwatch_read_arm); the game's first access to one marks the target (cpu_reads), read back after every scene
 * from then on. The graphics code's own accesses (inside gfx_dispatch.c's lock) don't count. RECOMP_GPU_NO_READ_WATCH=1: off. */
extern __thread int gfx_host_depth;
static uint32_t rw_pending[16]; static int rw_npending;
static void read_hook(uint32_t addr) {   /* (from the fault handler, any thread: records only) */
	if (gfx_host_depth) return;
	const int i = __atomic_fetch_add(&rw_npending, 1, __ATOMIC_ACQ_REL);
	if (i < 16) __atomic_store_n(&rw_pending[i], addr, __ATOMIC_RELEASE);
}
static void read_watch_marks(void) {
	int n = __atomic_exchange_n(&rw_npending, 0, __ATOMIC_ACQ_REL); if (n > 16) n = 16;
	for (int k = 0; k < n; k++) {
		const uint32_t a = __atomic_exchange_n(&rw_pending[k], 0, __ATOMIC_ACQ_REL);
		for (int i = 0; a && i < ntargets; i++) {
			TargetEntry *t = &targets[i]; if (!t->color || !t->addr || t->cpu_reads) continue;
			GfxTarget g = target_entry_as_gfx(t); const uint32_t hi = t->addr + (uint32_t)gfx_target_bpp(&g) * t->width * t->height;
			if (a < t->addr || a >= hi) continue;
			t->cpu_reads = 1;
			fprintf(stderr, "    gpu: the game reads target %#x %ux%u on the CPU (at +%#x): read back after every scene from now on\n", t->addr, t->width, t->height, a - t->addr);
		}
	}
}
static void readback_enqueue(TargetEntry *e) {
	static int maxpx = -1, all, watch; if (maxpx < 0) { const char *v = getenv("RECOMP_GPU_READBACK_MAX"); maxpx = v ? atoi(v) : 32768; all = getenv("RECOMP_GPU_READBACK_ALL") != 0;
		watch = !getenv("RECOMP_GPU_NO_READ_WATCH") && gwatch_on(); if (watch) gwatch_set_read_hook(read_hook); }
	if (watch) read_watch_marks();
	if (!e || !e->addr || !e->gpu_dirty) return;
	if (!all && !e->cpu_reads && ((e->sampled && e->kind != TK_F32) || !maxpx || e->width * e->height > (uint32_t)maxpx)) {
		if (watch) { GfxTarget g = target_entry_as_gfx(e); e->arm_clock = gwatch_protect(0, 0); e->arm_gen = e->gen; gwatch_read_arm(e->addr, (uint32_t)gfx_target_bpp(&g) * e->width * e->height); }
		return;
	}   /* RECOMP_GPU_READBACK_ALL=1 (diagnosis): every scene's target, so guest memory holds what the console's would -- does the game read a target on the CPU the rule above misses? */
	readbacks_complete(e->addr, e->addr + 1);   /* an older copy of this one first */
	if (nreadbacks == MAXREADBACK) readbacks_complete(0, ~0u);
	uint32_t n = kind_bytes(e->kind) * e->width * e->height;
	SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = n };
	SDL_GPUTransferBuffer *xb = SDL_CreateGPUTransferBuffer(gpu(), &xci);
	if (!xb) return;
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
	SDL_GPUTexture *down = e->color;
	if (TSCALED(e) && target_lo(e)) {
		SDL_GPUBlitInfo bl = { .source = { .texture = e->color, .w = TSX(e, e->width), .h = TSY(e, e->height) }, .destination = { .texture = e->lo, .w = e->width, .h = e->height }, .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_NEAREST };
		SDL_BlitGPUTexture(cmd, &bl); down = e->lo;
	}
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTextureRegion src = { .texture = down, .w = e->width, .h = e->height, .d = 1 };
	SDL_GPUTextureTransferInfo dst = { .transfer_buffer = xb, .pixels_per_row = e->width, .rows_per_layer = e->height };
	SDL_DownloadFromGPUTexture(cp, &src, &dst);
	SDL_EndGPUCopyPass(cp);
	Readback *r = &readbacks[nreadbacks++]; r->frame = gpu_frame_no; r->pinned = 0;   /* (the slot may hold a compacted-away entry's flag) */
	r->e = e; r->t = target_entry_as_gfx(e); r->kind = e->kind; r->gen = e->gen; r->xb = xb;
	r->fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
	if (!r->fence) { SDL_ReleaseGPUTransferBuffer(gpu(), xb); nreadbacks--; return; }
	n_readbacks++;
}
void gfx_gpu_guest_writing(uint32_t addr, uint32_t len) {
	/* BEFORE the bytes land: a target the GPU has drawn into since its last download goes to guest
	 * memory first, so the write replaces only the bytes it covers -- a capture's per-draw restore
	 * of a 2.7 KB texture window at the top of Unit 13's bloom pyramid marked the whole 512 KB
	 * target for re-upload, and the re-upload brought back whatever stale bytes the rest of guest
	 * memory held (every bloom level came out a flat red) */
	gwatch_write_begin(addr, len);   /* the pages open once for the whole copy, not a fault each (texture change detection: get_texture) */
	if (!gpu()) return;
	readbacks_complete(addr, addr + len);   /* a pending readback lands first: the write replaces it */
	/* the pending draws (see "the draw batch") read nothing from guest memory -- their vertices, LDST
	 * windows and textures were taken when recorded -- and their depth never comes down to it: only a
	 * download of the scene's target below has to wait for them (target_download_floats flushes) */
	for (int i = 0; i < ntargets; i++) {
		TargetEntry *e = &targets[i]; if (!e->color || !e->gpu_dirty) continue;
		GfxTarget t = target_entry_as_gfx(e); uint32_t hi = e->addr + (uint32_t)gfx_target_bpp(&t) * e->width * e->height;
		if (addr < hi && addr + len > e->addr) { sync_why = "(before a guest write)"; target_download_to_guest(e); }
	}
}
void gfx_gpu_guest_reading(uint32_t addr, uint32_t len) {   /* gfx_gpu_guest_writing's download without the write: a transfer's source stays the GPU's (marked written, the target re-uploaded before every next GPU use -- Killzone's streak strip each frame) */
	if (!gpu()) return;
	readbacks_complete(addr, addr + len);
	for (int i = 0; i < ntargets; i++) {
		TargetEntry *e = &targets[i]; if (!e->color || !e->gpu_dirty) continue;
		GfxTarget t = target_entry_as_gfx(e); uint32_t hi = e->addr + (uint32_t)gfx_target_bpp(&t) * e->width * e->height;
		if (addr < hi && addr + len > e->addr) { sync_why = "(before a guest read)"; target_download_to_guest(e); }
	}
}
void gfx_gpu_guest_written(uint32_t addr, uint32_t len) {
	gwatch_write_end(addr, len);
	if (!gpu()) return;
	for (int i = 0; i < ntargets; i++) {
		TargetEntry *e = &targets[i]; if (!e->color) continue;
		GfxTarget t = target_entry_as_gfx(e); uint32_t hi = e->addr + (uint32_t)gfx_target_bpp(&t) * e->width * e->height;
		if (addr < hi && addr + len > e->addr) { e->cpu_dirty = 1; e->gpu_dirty = 0; if (trace_sync()) fprintf(stderr, "gpu trace: guest wrote [%#x, +%u) over target %#x: re-upload before its next use\n", addr, len, e->addr); }
	}
	for (int i = 0; i < MAXDEPTHG; i++) {
		DepthEntry *de = &depthsg[i]; if (!de->tex) continue;
		uint32_t hi = de->key + 4u * de->w * de->h;   /* generous: every depth/stencil format is at most 4 bytes a sample */
		if (addr < hi && addr + len > de->key) de->gpu_newer = 0;
	}
}
/* every GPU target -> guest memory (gfxreplay's RECOMP_REPLAY_DRAWS dump: the state mid-frame) */
void gfx_gpu_sync_all(void) { if (!gpu()) return; batch_flush("sync to guest"); readbacks_complete(0, ~0u); for (int i = 0; i < ntargets; i++) if (targets[i].gpu_dirty) target_download_to_guest(&targets[i]); }
static int target_switch_kind(TargetEntry *e, int kind) {
	if (!e || e->kind == kind) return 1;
	if (e != scene_entry || scene_snap || !SDL_GPUTextureSupportsFormat(gpu(), kind_format(kind), SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)) return 0;
	batch_flush("target storage changed");
	readbacks_complete(e->addr, e->addr + target_bytes(e));
	if (e->gpu_dirty) { sync_why = "(target storage changed)"; target_download_to_guest(e); }
	SDL_GPUTextureCreateInfo ci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = kind_format(kind), .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
		.width = TSX(e, e->width), .height = TSY(e, e->height), .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
	SDL_GPUTexture *color = SDL_CreateGPUTexture(gpu(), &ci);
	if (!color) { rscale_alloc_failed("target storage switch", TSX(e, e->width), TSY(e, e->height)); fprintf(stderr, "    gpu: target %#x raw storage: %s\n", e->addr, SDL_GetError()); return 0; }   /* caller soft-fallbacks the draw */
	if (e->color) SDL_ReleaseGPUTexture(gpu(), e->color);
	if (e->fetch_copy) SDL_ReleaseGPUTexture(gpu(), e->fetch_copy);
	if (e->lo) SDL_ReleaseGPUTexture(gpu(), e->lo);
	if (e->snap) SDL_ReleaseGPUTexture(gpu(), e->snap);
	e->color = color; e->fetch_copy = e->lo = e->snap = 0; e->format = scene_target.format; e->kind = kind;
	bind_serial++;   /* vc215-fix: kind/format/bpp target berubah = struktur tabel berubah */
	e->cpu_dirty = 1; e->gpu_dirty = 0; e->gen = ++write_clock;
	return 1;
}
/* a scene's visibility results are in guest memory before it ends (RECOMP_VIS_SYNC=0: a frame or so later, as they come
 * back). The game reads them once the scene's notification says it is done, and the host writes notifications at the
 * kick, right after this: read a frame late, Killzone's occlusion culling hid what had just come into view -- objects and
 * NPCs flashing in and out, at every cutscene cut. Waiting costs the scene's GPU time, on scenes with queries only.
 * The default now holds the scene's notification back instead (gfx_gpu_vis_defer): the counts still come before it, and
 * the render thread goes on. Waiting here held a render thread on the GPU every scene with queries: windowed at 3x and
 * 21:9 on the RTX laptop, 36 fps waiting against 47 not (2026-10-26). Not waiting at all read Killzone's flares late
 * (their count is their brightness): a red or blue light shone through whatever had just moved in front of it.
 * RECOMP_VIS_SYNC=1 waits here as before, =set for SET tests only (flares late), =0 never (counts late). */
static int vis_sync(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_VIS_SYNC"); v = !e || !*e ? 3 : *e == '0' ? 0 : !strcmp(e, "set") ? 2 : 1; } return v; }   /* 3 defer, 1 all, 2 SET only, 0 none */
int gfx_gpu_scene_open_on(uint32_t base) {   /* (under the lock) a scene into base being drawn by another thread: gfx_present waits for it */
	return scene_open && base && scene_target.data == base && !pthread_equal(scene_thread, pthread_self());
}
void gfx_gpu_end_scene(void) {
	scene_open = 0;
	if (scene_hud && scene_nrecs < SCENE_RECS) {   /* (disp_note's scene record) */
		extern void plat_thread_name(char *buf, size_t n); SceneRec *r = &scene_recs[scene_nrecs++];   /* (a guest thread's host thread carries its name) */
		r->base = scene_target.data; r->draws = (uint16_t)(scene_disp_draws > 65535 ? 65535 : scene_disp_draws);
		plat_thread_name(r->th, sizeof r->th); if (!r->th[0]) snprintf(r->th, sizeof r->th, "?");
	}
	scene_disp_draws = 0;
	if (mv_scene_nd) {   /* (RECOMP_MV_SCENES: the main scene's draws, as runs) */
		char out[512]; int n = 0; mv_scene_draws[mv_scene_nd] = 0;
		for (int i = 0; i < mv_scene_nd && n < (int)sizeof out - 16; ) { int j = i; while (j < mv_scene_nd && mv_scene_draws[j] == mv_scene_draws[i]) j++; n += snprintf(out + n, sizeof out - (size_t)n, "%d%c ", j - i, mv_scene_draws[i]); i = j; }
		fprintf(stderr, "    mv scenes: frame %llu scene %d: draws %s\n", (unsigned long long)mv_qframe, mv_scene_no - 1, out); mv_scene_nd = 0;
	}
	if (scene_soft) { gfx_soft_end_scene(); scene_soft = 0; }
	if (gpu()) {
		batch_flush("end of scene");
		const SsaoCamera *cam = ao_scene && ao_draws >= 30 && scene_entry && scene_depth_entry && scene_depth_entry->tex ? ao_camera() : 0;
		if (cam && ssao_apply(gpu(), scene_entry->color, kind_format(scene_entry->kind), scene_depth_entry->tex, TSX(scene_entry, scene_entry->width), TSY(scene_entry, scene_entry->height), cam)) n_ao++;   /* before anything reads the scene */
		ao_scene = 0;
		if (scene_entry) readback_enqueue(scene_entry);
		if (vis_pending() && (vis_sync() == 1 || (vis_sync() == 2 && vis_pending_set()))) vis_complete(1);
	}
}

static void target_sync_for_cpu(TargetEntry *e) { if (e && e->addr && e->gpu_dirty) { uint64_t t0 = us_now(); target_download_to_guest(e); t_tsync += us_now() - t0; } }
static void target_sync_for_gpu(TargetEntry *e) { if (e && e->addr && e->cpu_dirty) { uint64_t t0 = us_now(); target_upload_from_guest(e); t_tsync += us_now() - t0; } }

/* ---------------------------------------------------------------- target views
 * A texture over memory a GPU render target (or depth surface) owns, in another format, layout or
 * sub-rectangle: Unit 13's lighting reads its F32F32 G-buffer as 1440-wide U8U8U8U8 / S8S8S8S8
 * bytes, its depth buffer as X8U24, its HDR buffer as U2F10F10F10, and its bloom pyramid as strided
 * sub-rectangles of one F11F11F10 atlas -- every frame. Decoding those from guest memory meant a
 * download (fence wait + float encode), a per-texel decode and a 4-16 byte/texel upload per view per
 * frame: 130 of a 752 ms level frame. A view is instead rendered on the GPU: a full-screen pass
 * reads the source texture's pixels and writes what gfx_soft.c's texel() would decode from the
 * bytes the target would have stored (same quantisation, same component rules) into an RGBA32F
 * texture the draw then samples like any other. It is rebuilt only when the source has new content
 * (TargetEntry.gen; DepthEntry.zgen, its depth plane). Pairs this doesn't know fall back to the guest-memory path, traced. */
typedef struct { uint32_t off_bytes, tex_stride, tgt_stride, tex_bpp, tgt_bpp, mode, tgt_w, tgt_h, swz[4], scale, scale_y, ms_x, ms_y;
	uint32_t vfmt; uint32_t ident; } ViewU;   /* ident (Senran v89, host-side like vfmt): identity F32 depth view, view_depth_ident.frag */   /* the shader's uniforms (the first 16 words, pushed to the GPU as-is); swz: per output component, the decoded component 0-3 or 4 = zero, 5 = one (gfx_soft.c's apply_swizzle); ms_x, ms_y: the source's guest memory holds that many samples a pixel across and down (an MSAA depth surface's, read at sample size), 0 = 1; vfmt (RECOMP_GPU_VIEW_FAST, appended: host-side only, never read by the shader): the view's own SDL_GPUTextureFormat, carried from view_format() at target_view() through batch_add_view/batch_flush's existing ViewU copy to view_pass, which picks the pipeline by it without either of those two functions' bodies changing */
static int batch_add_view(SDL_GPUTexture *dst, SDL_GPUTexture *src, int from_depth, const ViewU *u);   /* (the draw batch, below) */
static void view_pass(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *dst, SDL_GPUTexture *src, int from_depth, const ViewU *u);
static const char *view_msl =
	"#include <metal_stdlib>\nusing namespace metal;\n"
	"struct VOut { float4 position [[position]]; };\n"
	"vertex VOut main0(uint vid [[vertex_id]]) { float2 p[3] = { float2(-1,1), float2(3,1), float2(-1,-3) }; VOut o; o.position = float4(p[vid], 0, 1); return o; }\n"
	"struct ViewU { uint off_bytes, tex_stride, tgt_stride, tex_bpp, tgt_bpp, mode, tgt_w, tgt_h; uint4 swz; uint scale, scale_y, ms_x, ms_y; };\n"
	"static float4 swizzle(float4 c, uint4 z) { float4 o; for (uint k = 0u; k < 4u; k++) o[k] = z[k] < 4u ? c[z[k]] : z[k] == 4u ? 0.0 : 1.0; return o; }\n"
	/* gfx_soft.c's to_small_float / small_float: unsigned floats, 5-bit exponent (bias 15), mbits of mantissa, rounded half up */
	"static uint tsf(float f, uint mbits) { if (!(f > 0.0)) return 0u; if (f >= 65504.0) return (30u << mbits) | ((1u << mbits) - 1u); int e; float m = frexp(f, e); int be = e - 1 + 15;"
	" if (be <= 0) return uint(f * ldexp(1.0, 14 + int(mbits)) + .5) & ((1u << mbits) - 1u); uint mant = uint((m * 2.0 - 1.0) * float(1u << mbits) + .5); if (mant >> mbits) { mant = 0u; be++; } return (uint(be) << mbits) | mant; }\n"
	"static float sfl(uint v, uint mbits) { uint e = v >> mbits, m = v & ((1u << mbits) - 1u); if (e == 0u) return ldexp(float(m), -14 - int(mbits)); if (e == 31u) return m != 0u ? 0.0 : 65504.0; return ldexp(1.0 + float(m) / float(1u << mbits), int(e) - 15); }\n"
	"static float q(float f, uint mbits) { return sfl(tsf(f, mbits), mbits); }\n"
	/* destination texel -> the source pixel holding its bytes (linear addressing in both; identity for same-layout full views) and which 32-bit word of that pixel;
	 * at render scale n both are n times the guest's size: the guest pixel's mapping, the same sub-pixel of the source's block */
	/* u.scale/scale_y in quarter units (0.5x = 2, 0.75x = 3, 1x = 4, 1.5x = 6): guest p = P*4/sc, f the offset in its block (view_common.glsl's twin) */
	"static uint2 srcpix(uint2 P, constant ViewU &u, thread uint &sub) { uint2 sc = uint2(u.scale, u.scale_y), p = P * 4u / sc, f = P - (p * sc + 2u) / 4u; uint b = u.off_bytes + (p.y * u.tex_stride + p.x) * u.tex_bpp; uint pix = b / u.tgt_bpp; sub = (b % u.tgt_bpp) / 4u;"
	" uint2 q = min(uint2(pix % u.tgt_stride, pix / u.tgt_stride) / max(uint2(u.ms_x, u.ms_y), uint2(1u)), uint2(u.tgt_w - 1u, u.tgt_h - 1u)); return min((q * sc + 2u) / 4u + f, (uint2(u.tgt_w, u.tgt_h) * sc + 2u) / 4u - 1u); }\n"
	"static float s8(uint bb) { int v = int(bb); if (v >= 128) v -= 256; return v <= -127 ? -1.0 : float(v) / 127.0; }\n"
	/* the sRGB transfer function both ways (an sRGB texture's decoded values <-> the bytes it stores) */
	"static float3 enc(float3 x) { return select(1.055 * pow(x, float3(1.0 / 2.4)) - 0.055, 12.92 * x, x <= 0.0031308); }\n"
	"static float3 dec(float3 x) { return select(pow((x + 0.055) / 1.055, float3(2.4)), x / 12.92, x <= 0.04045); }\n"
	"fragment float4 main0_view(VOut in [[stage_in]], texture2d<float> src [[texture(0)]], sampler s [[sampler(0)]], constant ViewU &u [[buffer(0)]]) {\n"
	"  if (u.mode == 7u || u.mode == 8u) {\n"   /* a GXM transfer downscale (gfx_gpu_transfer_downscale): the 2x2 box of source guest pixels from off_bytes (rows of tgt_stride pixels) at the same sub-pixel, on the stored bytes (mode 8: an sRGB source and destination, whose bytes are its encoded values) */
	"    uint2 sc = uint2(u.scale, u.scale_y), P = uint2(in.position.xy), p = P * 4u / sc, f = P - (p * sc + 2u) / 4u; uint o0 = u.off_bytes / 4u;\n"
	"    uint2 org = uint2(o0 % u.tgt_stride, o0 / u.tgt_stride) + 2u * p, lim = uint2(u.tgt_w - 1u, u.tgt_h - 1u); uint4 s = uint4(0u);\n"
	"    for (uint d = 0u; d < 4u; d++) { float4 c = src.read((min(org + uint2(d & 1u, d >> 1u), lim) * sc + 2u) / 4u + f); if (u.mode == 8u) c.rgb = enc(c.rgb); s += uint4(saturate(c) * 255.0 + 0.5); }\n"
	"    float4 r = float4((s + 2u) / 4u) / 255.0; if (u.mode == 8u) r.rgb = dec(r.rgb); return r; }\n"
	"  uint sub; uint2 sp = srcpix(uint2(in.position.xy), u, sub); float4 c = src.read(sp);\n"
	"  if (u.mode == 5u || u.mode == 6u) return swizzle(float4(c.r, 0.0, 0.0, 1.0), u.swz);\n"                   /* U8, F32 (one component) */
	"  if (u.mode == 1u) return float4(q(c.r, 6u), q(c.g, 6u), q(c.b, 5u), 1.0);\n"                          /* F11F11F10 */
	"  if (u.mode == 2u) { float al = c.a <= 0.0 ? 0.0 : c.a >= 1.0 ? 3.0 : floor(c.a * 3.0 + .5); return float4(q(c.r, 5u), q(c.g, 5u), q(c.b, 5u), al / 3.0); }\n"   /* U2F10F10F10 */
	"  if (u.mode == 3u || u.mode == 4u || u.mode == 9u || u.mode == 10u) { uint w;\n"   /* the pixel's words as U8U8U8U8 / S8S8S8S8 bytes; modes 9/10 rebuild them from exact R16G16B16A16_UNORM halves */
	"    if (u.mode >= 9u) { uint lo = uint(saturate(sub == 0u ? c.r : c.b) * 65535.0 + 0.5), hi = uint(saturate(sub == 0u ? c.g : c.a) * 65535.0 + 0.5); w = lo | (hi << 16); }\n"
	"    else w = as_type<uint>(sub == 1u ? c.g : sub == 2u ? c.b : sub == 3u ? c.a : c.r); float4 o; bool unorm = u.mode == 3u || u.mode == 9u;\n"
	"    for (uint k = 0u; k < 4u; k++) { uint bb = (w >> (8u * k)) & 255u; o[k] = unorm ? float(bb) / 255.0 : s8(bb); } return swizzle(o, u.swz); }\n"
	"  return swizzle(c, u.swz); }\n"                                                                                           /* 0: the same values (F16x4, U8x4) */
	"fragment float4 main0_view_depth(VOut in [[stage_in]], depth2d<float> src [[texture(0)]], sampler s [[sampler(0)]], constant ViewU &u [[buffer(0)]]) {\n"
	"  uint sub; uint2 sp = srcpix(uint2(in.position.xy), u, sub); float d = src.read(sp); if (u.mode == 2u) return swizzle(float4(d, 0.0, 0.0, 1.0), u.swz); float m = u.mode == 1u ? 65535.0 : 16777215.0; float qd = floor(d * m + .5) / m; return float4(qd, qd, qd, 1.0); }\n";   /* X8U24: 24-bit depth, as the software path stores and reads it; mode 1, D16 read as U16: 16-bit; mode 2 (Senran v10), an F32/F32M texture over an F32 depth surface: the depth itself, unquantised, through the texture's one-component swizzle (Senran's shadowMap fmt 0x12005000: RRR1) */
/* ---------------------------------------------------------------- RECOMP_GPU_VIEW_FAST
 * Two independent changes to the view pass above, both off at RECOMP_GPU_VIEW_FAST=0 (the view_msl /
 * view_pipeline / RGBA32F-only pass just above, unchanged):
 * 1. Narrow view textures. view_entry's RGBA32F texture is wider than most decodes need: a byte view
 *    (mode 3/4/9/10) only ever writes n/255 or v/127 per channel, an identity view of an F16 target (mode 0)
 *    only ever holds f16-exact values, F11F11F10 tiles (mode 1) decode to exactly the f11/f10 grid. view_format
 *    picks the narrowest exact format for those (point-sampled only: a linear-filtered view keeps RGBA32F,
 *    since filtering a narrow format isn't the same arithmetic as filtering floats); the HDR view (mode 2,
 *    U2F10F10F10) stays RGBA32F -- its 2-bit alpha's 1/3, 2/3 aren't f16-exact. Byte views drop from 16 to 1
 *    byte a texel. Checked byte-identical against RGBA32F on 5 U13/Uncharted captures.
 * 2. Baked per-view shaders. srcpix's addressing (a division and a modulo by the uniform's tgt_stride, plus
 *    the mode dispatch) runs the same for every fragment of a view pass with values that are the same for
 *    every fragment of THAT view -- but they are still a per-draw uniform read to the general shader above,
 *    which cannot fold them. view_msl_variant re-renders the exact same shader text with one view's ViewU
 *    baked in as a MSL `constant` global instead of a push-constant parameter (a source-text transform of
 *    view_msl itself -- the three places that mention the parameter are removed by exact substring match,
 *    so a change to view_msl's shape that breaks one simply fails the match and view_pipeline_for falls
 *    back to the general pipeline, never emits a wrong shader): the Metal compiler then has a compile-time
 *    divisor for the division/modulo (its usual strength reduction, not row-alignment math) and a compile-
 *    time mode, so every other mode's branch -- and HDR's frexp/ldexp quantiser when the mode isn't 2 -- is
 *    dead code. Pipelines are cached per (from_depth, format, and every ViewU field the generated text
 *    depends on) in a 32-entry LRU (views themselves top out at MAXVIEW below, so 32 variants comfortably
 *    covers one scale's steady state); on a cache miss or a compile failure the general pipeline above
 *    runs instead, at the correct (possibly narrow) format either way -- never a format mismatch against
 *    the view's own texture. */
static int view_fast_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_GPU_VIEW_FAST"); v = !(e && *e && atoi(e) == 0); } return v; }   /* RECOMP_GPU_VIEW_FAST=0: today's views (RGBA32F, the general shader above, unchanged) */
/* every format view_format can return (kind_format's included: mode 0's), each with its own general pipeline. A format
 * missing here once shared slot 0 with RGBA32F: the slot's pipeline was built at whichever of the two asked first, and
 * the other's views were drawn by a pipeline of the wrong colour format -- an RGBA32F pipeline into an sRGB RGBA8 view
 * leaves each texel holding the float bits of its red channel. The sRGB views (564ef9f) went that way whenever the baked
 * cache was full during a flush: Killzone's store cards in rainbow noise after a while in play, every time on Vulkan,
 * which has only the general pipelines (2026-10-17) */
static const SDL_GPUTextureFormat view_fmts[] = { SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_SNORM, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT, SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT, SDL_GPU_TEXTUREFORMAT_R32_FLOAT,
                                                  SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB };
#define NVIEWFMT ((int)(sizeof view_fmts / sizeof *view_fmts))
static int view_fmt_index(SDL_GPUTextureFormat f) { for (int i = 0; i < NVIEWFMT; i++) if (view_fmts[i] == f) return i; return -1; }
/* the view's own texture format: RGBA32F unless VIEW_FAST, a linear-filtered view (filtering a narrow
 * format isn't exact), a depth view, or an unsupported narrow format on this GPU */
static SDL_GPUTextureFormat view_format(int from_depth, int mode, int src_kind, int filtered, const uint32_t swz[4]) {
	SDL_GPUTextureFormat f = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
	/* Senran v25: one-component F32 depth (mode 2, shadowMap RRR1) / F32 colour (mode 6) views
	 * only need the R word: R32_FLOAT is 4 B/texel instead of RGBA32F's 16, and the consuming
	 * shader expands (d,0,0,1) back to (d,d,d,1) via tex_rrep. Any other swizzle, a filtered
	 * view on a GPU without R32 colour-target+sampler support, or VIEW_FAST=0 keeps RGBA32F.
	 * Linear filtering: the RGBA32F view it replaces already required float-linear on this GPU. */
	if (view_fast_on() && swz && swz[0] == 0 && swz[1] == 0 && swz[2] == 0 && swz[3] == 5 &&
	    ((from_depth && mode == 2) || (!from_depth && mode == 6)) &&
	    SDL_GPUTextureSupportsFormat(gpu(), SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTURETYPE_2D,
	                                 SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER))
		return SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
	if (!view_fast_on() || from_depth || filtered) return f;
	switch (mode) {
	case 3: case 5: case 9: f = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; break;
	case 4: case 10: f = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_SNORM; break;
	case 0: f = src_kind == TK_F32 ? SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT : kind_format(src_kind); break;
	case 1: f = SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT; break;
	/* mode 2 (HDR, U2F10F10F10): stays RGBA32F -- the 2-bit alpha is not f16-exact */
	}
	if (f != SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT && !SDL_GPUTextureSupportsFormat(gpu(), f, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)) f = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
	return f;
}
/* the shared vertex shader (view_msl's main0: no ViewU, nothing to bake -- every pipeline below, general or baked, uses this one) */
static SDL_GPUShader *view_vertex_shader(void) {
	static SDL_GPUShader *vs; static int tried;
	if (tried) return vs;
	tried = 1;
	vs = builtin_shader(view_msl, "main0", vk_fullscreen_vert, sizeof vk_fullscreen_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
	if (!vs) fprintf(stderr, "    gpu: view vertex shader: %s\n", SDL_GetError());
	return vs;
}
/* view_msl's own two fragment entrypoints, at a given output format (used for every view when VIEW_FAST
 * is off, on Vulkan (vk/view.frag, vk/view_depth.frag), and as the exact-format fallback when a baked
 * variant's compile fails): a cache keyed on the output format (view_fmts) */
static SDL_GPUGraphicsPipeline *view_pipeline_general(int from_depth, SDL_GPUTextureFormat fmt) {
	static SDL_GPUGraphicsPipeline *pipes[2][NVIEWFMT]; static SDL_GPUShader *fsg[2]; static int tried;
	int fi = view_fmt_index(fmt);
	if (fi < 0) {   /* no pipeline: view_render declines and the texture decodes from guest memory, slower but right */
		static int said; if (!said++) fprintf(stderr, "    gpu: no view pipeline for texture format %d (add it to view_fmts): those views go through guest memory\n", (int)fmt);
		return 0;
	}
	if (pipes[from_depth][fi]) return pipes[from_depth][fi];
	SDL_GPUShader *vsh = view_vertex_shader();
	if (!vsh) return 0;
	if (!tried) {
		tried = 1;
		for (int k = 0; k < 2; k++) {
			const char *entry = k == 0 ? "main0_view" : "main0_view_depth";
			fsg[k] = builtin_shader(view_msl, entry, k == 0 ? vk_view_frag : vk_view_depth_frag, k == 0 ? sizeof vk_view_frag : sizeof vk_view_depth_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
			if (!fsg[k]) fprintf(stderr, "    gpu: view shader (general) %s: %s\n", entry, SDL_GetError());
		}
	}
	if (!fsg[from_depth]) return 0;
	SDL_GPUGraphicsPipelineCreateInfo ci = {0};
	ci.vertex_shader = vsh; ci.fragment_shader = fsg[from_depth];
	ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	ci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
	ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
	SDL_GPUColorTargetDescription ctd = { .format = fmt };
	ci.target_info.num_color_targets = 1; ci.target_info.color_target_descriptions = &ctd;
	pipes[from_depth][fi] = gfx_pipeline_create(gpu(), &ci);
	if (!pipes[from_depth][fi]) fprintf(stderr, "    gpu: view pipeline (general, fmt %d): %s\n", (int)fmt, SDL_GetError());
	return pipes[from_depth][fi];
}
/* Senran v89: identity depth-view pipeline (shaders/view_depth_ident.frag), R32 only.
 * Vulkan only -- on MSL builtin_shader would compile view_msl's entry, so refuse there
 * and view_pass falls back to the general depth view. RECOMP_SHADOW_IDENT_VIEW=0 also
 * refuses (target_view then never sets ident). Creation failure: general path. */
static int shadow_ident_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_SHADOW_IDENT_VIEW"); v = !(e && *e == '0'); } return v; }
static int shadow_ident_odd_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_SHADOW_IDENT_ODD"); v = e && *e && *e != '0'; } return v; }   /* v91: 1 = v90 ident at 1.5x too */
static SDL_GPUGraphicsPipeline *view_pipeline_ident(void) {
	static SDL_GPUGraphicsPipeline *pipe; static int tried;
	if (tried) return pipe;
	tried = 1;
	if (SDL_GetGPUShaderFormats(gpu()) & SDL_GPU_SHADERFORMAT_MSL) return 0;
	SDL_GPUShader *vsh = view_vertex_shader();
	SDL_GPUShader *fsh = builtin_shader(view_msl, "main0_view_depth", vk_view_depth_ident_frag, sizeof vk_view_depth_ident_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
	if (!vsh || !fsh) { fprintf(stderr, "    gpu: identity depth view unavailable: general view\n"); return 0; }
	SDL_GPUGraphicsPipelineCreateInfo ci = {0};
	ci.vertex_shader = vsh; ci.fragment_shader = fsh;
	ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	ci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
	ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
	SDL_GPUColorTargetDescription ctd = { .format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT };
	ci.target_info.num_color_targets = 1; ci.target_info.color_target_descriptions = &ctd;
	pipe = gfx_pipeline_create(gpu(), &ci);
	if (!pipe) fprintf(stderr, "    gpu: identity depth view pipeline unavailable: general view\n");
	return pipe;
}
/* Senran v13 aux pass (above, with the textures): shaders/yuv.frag's SPIR-V, this MSL twin, the
 * view pass's full-screen triangle. Pipelines cached per (output format, ONE/ONE blend or none):
 * YUV conversion writes RGBA8 unblended, the delta composite adds into the scene's own format.
 * Returns 0 when no pipeline could be made (the caller falls back: CPU decode / normal draws). */
static const char *aux_msl =
	"#include <metal_stdlib>\nusing namespace metal;\n"
	"struct VOut { float4 position [[position]]; };\n"
	"struct AuxU { uint4 p; float4 q; };\n"
	"fragment float4 main0_aux(VOut in [[stage_in]], texture2d<float> t0 [[texture(0)]], texture2d<float> t1 [[texture(1)]], texture2d<float> t2 [[texture(2)]],\n"
	"                          sampler s0 [[sampler(0)]], sampler s1 [[sampler(1)]], sampler s2 [[sampler(2)]], constant AuxU &u [[buffer(0)]]) {\n"
	"  if (u.p.x == 1u) { float2 uv = in.position.xy * u.q.xy; return t0.sample(s0, uv) - t1.sample(s1, uv); }\n"
	"  uint2 P = uint2(in.position.xy);\n"
	"  float yy = floor(t0.read(P).r * 255.0 + 0.5);\n"
	"  float a, b;\n"
	"  if (u.p.w != 0u) { a = floor(t1.read(P / 2u).r * 255.0 + 0.5); b = floor(t2.read(P / 2u).r * 255.0 + 0.5); }\n"
	"  else { float2 c = t1.read(P / 2u).rg; a = floor(c.r * 255.0 + 0.5); b = floor(c.g * 255.0 + 0.5); }\n"
	"  float uu = u.p.z != 0u ? a : b, vv = u.p.z != 0u ? b : a;\n"
	"  float Y = u.p.y != 0u ? yy / 255.0 : (yy - 16.0) * (1.0 / 219.0);\n"
	"  float U = u.p.y != 0u ? (uu - 128.0) / 255.0 : (uu - 128.0) * (1.0 / 224.0);\n"
	"  float V = u.p.y != 0u ? (vv - 128.0) / 255.0 : (vv - 128.0) * (1.0 / 224.0);\n"
	"  return float4(saturate(float3(Y + 1.402 * V, Y - 0.344136 * U - 0.714136 * V, Y + 1.772 * U)), 1.0); }\n";
static SDL_GPUGraphicsPipeline *aux_pipeline(SDL_GPUTextureFormat fmt, int add_blend) {
	static struct { SDL_GPUTextureFormat fmt; int add; SDL_GPUGraphicsPipeline *pipe; } cache[8]; static int ncache;
	for (int i = 0; i < ncache; i++) if (cache[i].fmt == fmt && cache[i].add == add_blend) return cache[i].pipe;
	if (ncache == 8) return 0;
	SDL_GPUShader *vsh = view_vertex_shader();
	static SDL_GPUShader *fsh; static int tried;
	if (!tried) {
		tried = 1;
		fsh = builtin_shader(aux_msl, "main0_aux", vk_yuv_frag, sizeof vk_yuv_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 1);
		if (!fsh) fprintf(stderr, "    gpu: aux shader (yuv/delta): %s\n", SDL_GetError());
	}
	if (!vsh || !fsh) return 0;
	SDL_GPUGraphicsPipelineCreateInfo ci = {0};
	ci.vertex_shader = vsh; ci.fragment_shader = fsh;
	ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	ci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
	ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
	SDL_GPUColorTargetDescription ctd = { .format = fmt };
	if (add_blend) {   /* the delta: scene += mix_lo - mix_seed, alpha too */
		ctd.blend_state.enable_blend = true;
		ctd.blend_state.src_color_blendfactor = ctd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
		ctd.blend_state.src_alpha_blendfactor = ctd.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
		ctd.blend_state.color_blend_op = ctd.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
	}
	ci.target_info.num_color_targets = 1; ci.target_info.color_target_descriptions = &ctd;
	SDL_GPUGraphicsPipeline *pipe = gfx_pipeline_create(gpu(), &ci);
	if (!pipe) { fprintf(stderr, "    gpu: aux pipeline fmt %d add %d: %s\n", (int)fmt, add_blend, SDL_GetError()); return 0; }
	cache[ncache].fmt = fmt; cache[ncache].add = add_blend; cache[ncache].pipe = pipe; ncache++;
	return pipe;
}
static int aux_pass(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *dst, uint32_t dw, uint32_t dh, SDL_GPUTexture *s0, SDL_GPUTexture *s1, SDL_GPUTexture *s2,
                    const AuxU *u, const SDL_Rect *scissor, SDL_GPULoadOp load_op, int add_blend, SDL_GPUTextureFormat fmt) {
	SDL_GPUGraphicsPipeline *pipe = aux_pipeline(fmt, add_blend);
	if (!pipe || !dst || !s0 || !s1 || !s2) return 0;
	static SDL_GPUSampler *linear;
	if (!linear) { SDL_GPUSamplerCreateInfo ci = {0}; ci.min_filter = ci.mag_filter = SDL_GPU_FILTER_LINEAR; ci.address_mode_u = ci.address_mode_v = ci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE; linear = SDL_CreateGPUSampler(gpu(), &ci); }
	SDL_GPUSampler *smp = u->p[0] == 1 ? linear : nearest_sampler();   /* delta upsamples bilinearly; YUV texel-fetches */
	if (!smp) return 0;
	SDL_GPUColorTargetInfo ct = { .texture = dst, .load_op = load_op, .store_op = SDL_GPU_STOREOP_STORE };
	SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &ct, 1, 0);
	if (pass_count_on()) pc_other_pass(&pass_count);
	SDL_BindGPUGraphicsPipeline(rp, pipe);
	SDL_GPUViewport vp = { 0, 0, (float)dw, (float)dh, 0.0f, 1.0f };
	SDL_SetGPUViewport(rp, &vp);
	SDL_Rect sc = scissor ? *scissor : (SDL_Rect){ 0, 0, (int)dw, (int)dh };
	SDL_SetGPUScissor(rp, &sc);
	SDL_GPUTextureSamplerBinding b[3] = { { s0, smp }, { s1, smp }, { s2, smp } };
	SDL_BindGPUFragmentSamplers(rp, 0, b, 3);
	SDL_PushGPUFragmentUniformData(cmd, 0, u, sizeof *u);
	SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
	SDL_EndGPURenderPass(rp);
	return 1;
}
/* one in-place substring replacement (0: `from` not found, buf unchanged); view_msl_variant's safety net --
 * every call site checks its expected match count and gives up on the baked shader, never a partial edit */
static int str_replace1(char *buf, size_t cap, const char *from, const char *to) {
	char *p = strstr(buf, from);
	if (!p) return 0;
	size_t flen = strlen(from), tlen = strlen(to), buflen = strlen(buf), taillen = buflen - (size_t)(p - buf) - flen;
	if (buflen - flen + tlen + 1 > cap) return 0;
	memmove(p + tlen, p + flen, taillen + 1);   /* +1: the NUL */
	memcpy(p, to, tlen);
	return 1;
}
static int str_replace_all(char *buf, size_t cap, const char *from, const char *to) { int n = 0; while (str_replace1(buf, cap, from, to)) n++; return n; }
/* view_msl's main0_view / main0_view_depth / srcpix, unchanged, with one view's ViewU baked in as a
 * `constant` global in place of the [[buffer(0)]] parameter (see the design comment above view_fast_on):
 * every occurrence of that parameter is removed from view_msl's own text by exact match (0 on any
 * mismatch: the caller falls back to the general, unbaked pipeline, byte-identical either way since it's
 * the same formula, just not constant-folded) */
static const char *view_msl_variant(const ViewU *u) {
	static char buf[8192];
	size_t n = strlen(view_msl);
	if (n + 1 > sizeof buf) return 0;
	memcpy(buf, view_msl, n + 1);
	if (!str_replace1(buf, sizeof buf, "constant ViewU &u, thread uint &sub", "thread uint &sub")) return 0;   /* srcpix's declaration (1) */
	if (str_replace_all(buf, sizeof buf, ", constant ViewU &u [[buffer(0)]]", "") != 2) return 0;               /* both entrypoints' parameter */
	if (str_replace_all(buf, sizeof buf, "(uint2(in.position.xy), u, sub)", "(uint2(in.position.xy), sub)") != 2) return 0;   /* both entrypoints' call into srcpix */
	/* one sample a pixel (every view but an MSAA depth surface's): srcpix and the struct as they were before ms_x/ms_y, so the
	 * text, and with it the library and pipeline this machine's archive keeps for it, is the same as before */
	const int ms = u->ms_x > 1 || u->ms_y > 1;
	if (!ms && !str_replace1(buf, sizeof buf, " / max(uint2(u.ms_x, u.ms_y), uint2(1u))", "")) return 0;
	char decl[384];
	if (ms) snprintf(decl, sizeof decl, "struct ViewU { uint off_bytes, tex_stride, tgt_stride, tex_bpp, tgt_bpp, mode, tgt_w, tgt_h; uint4 swz; uint scale, scale_y, ms_x, ms_y; };\n"
		"constant ViewU u = { %uu, %uu, %uu, %uu, %uu, %uu, %uu, %uu, uint4(%uu,%uu,%uu,%uu), %uu, %uu, %uu, %uu };\n",
		u->off_bytes, u->tex_stride, u->tgt_stride, u->tex_bpp, u->tgt_bpp, u->mode, u->tgt_w, u->tgt_h, u->swz[0], u->swz[1], u->swz[2], u->swz[3], u->scale, u->scale_y, u->ms_x, u->ms_y);
	else snprintf(decl, sizeof decl, "struct ViewU { uint off_bytes, tex_stride, tgt_stride, tex_bpp, tgt_bpp, mode, tgt_w, tgt_h; uint4 swz; uint scale, scale_y; };\n"
		"constant ViewU u = { %uu, %uu, %uu, %uu, %uu, %uu, %uu, %uu, uint4(%uu,%uu,%uu,%uu), %uu, %uu };\n",
		u->off_bytes, u->tex_stride, u->tgt_stride, u->tex_bpp, u->tgt_bpp, u->mode, u->tgt_w, u->tgt_h, u->swz[0], u->swz[1], u->swz[2], u->swz[3], u->scale, u->scale_y);
	if (!str_replace1(buf, sizeof buf, "struct ViewU { uint off_bytes, tex_stride, tgt_stride, tex_bpp, tgt_bpp, mode, tgt_w, tgt_h; uint4 swz; uint scale, scale_y, ms_x, ms_y; };\n", decl)) return 0;
	return buf;
}
static uint64_t view_variant_hash(int from_depth, const ViewU *u) {
	uint64_t h = 1469598103934665603ULL;   /* FNV-1a over every field view_msl_variant bakes, plus vfmt and from_depth (view_format/view_pipeline_general's key) */
	uint32_t vals[14] = { (uint32_t)from_depth, (uint32_t)u->vfmt, u->mode, u->scale, u->off_bytes, u->tex_stride, u->tgt_stride, u->tex_bpp, u->tgt_bpp, u->tgt_w, u->tgt_h, u->scale_y, u->ms_x, u->ms_y };
	for (int i = 0; i < 14; i++) { h ^= vals[i]; h *= 1099511628211ULL; }
	for (int i = 0; i < 4; i++) { h ^= u->swz[i]; h *= 1099511628211ULL; }
	return h;
}
typedef struct ViewVariant { uint64_t key, used; SDL_GPUShader *fs; SDL_GPUGraphicsPipeline *pipe; int pending; } ViewVariant;   /* pending: a build worker is making fs/pipe */
#define MAXVIEWVARIANT 256   /* Killzone's level uses ~36 a frame at one render scale; menus, other scales and other games' views on top */
static ViewVariant view_variants[MAXVIEWVARIANT]; static int nview_variants; static uint64_t view_variant_clock;
/* evicted variants' shaders and pipelines: released at the end of the batch_flush that may still bind them (batch_flush, below) */
static struct { SDL_GPUShader *fs; SDL_GPUGraphicsPipeline *pipe; } view_released[MAXVIEWVARIANT]; static int nview_released;
static void view_released_free(void) {
	for (int i = 0; i < nview_released; i++) { if (view_released[i].pipe) SDL_ReleaseGPUGraphicsPipeline(gpu(), view_released[i].pipe); if (view_released[i].fs) SDL_ReleaseGPUShader(gpu(), view_released[i].fs); }
	nview_released = 0;
}
static void view_variant_build(ViewJob *j) {   /* on a build worker or the render thread: the shader and pipeline, then the slot is final */
	SDL_GPUShaderCreateInfo ci = {0};
	ci.code = (const Uint8 *)j->src; ci.code_size = strlen(j->src) + 1; ci.format = SDL_GPU_SHADERFORMAT_MSL;
	ci.entrypoint = j->entry; ci.stage = SDL_GPU_SHADERSTAGE_FRAGMENT; ci.num_samplers = 1; ci.num_uniform_buffers = 0;
#ifdef RECOMP_MTL_ARCHIVE
	/* this machine's archive: the variant's library when it has kept one (no compile at all), else the MSL, its library kept
	 * by its first pipeline; and the pipeline archived. Cold, each was a compile on the OS's shared compiler, queued behind
	 * whatever it had: 557 a session, ready in 0.4 s at the median and 14 s at the worst (2026-10-25) */
	MslLib lib = {0}; uint64_t fkey = 0;
	if (mtl_archive_on && !getenv("RECOMP_GPU_VIEW_COLD")) {
		const uint64_t k = text_key(j->src, j->entry);
		if (text_lib_get(k, &lib)) { ci.code = lib.air; ci.code_size = lib.n; ci.entrypoint = lib.entry; ci.format = SDL_GPU_SHADERFORMAT_METALLIB; }
		else fkey = k;
	}
	SDL_GPUShader *fs = SDL_CreateGPUShader(gpu(), &ci);
	if (fs && lib.air) __atomic_add_fetch(&n_view_libs, 1, __ATOMIC_RELAXED);
	if (!fs && lib.air) { ci.code = (const Uint8 *)j->src; ci.code_size = strlen(j->src) + 1; ci.format = SDL_GPU_SHADERFORMAT_MSL; ci.entrypoint = j->entry; fs = SDL_CreateGPUShader(gpu(), &ci); fkey = text_key(j->src, j->entry); }
	free(lib.air);
#else
	SDL_GPUShader *fs = SDL_CreateGPUShader(gpu(), &ci);
#endif
	SDL_GPUGraphicsPipeline *pipe = 0;
	if (!fs) fprintf(stderr, "    gpu: view shader (baked): %s\n", SDL_GetError());
	else {
		SDL_GPUGraphicsPipelineCreateInfo ci2 = {0};
		ci2.vertex_shader = j->vsh; ci2.fragment_shader = fs;
		ci2.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
		ci2.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; ci2.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
		ci2.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
		ci2.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
		SDL_GPUColorTargetDescription ctd = { .format = (SDL_GPUTextureFormat)j->fmt };
		ci2.target_info.num_color_targets = 1; ci2.target_info.color_target_descriptions = &ctd;
#ifdef RECOMP_MTL_ARCHIVE
		if (mtl_archive_on) mtl_archive_want(1, 0, fkey);
#endif
		pipe = gfx_pipeline_create(gpu(), &ci2);
#ifdef RECOMP_MTL_ARCHIVE
		if (mtl_archive_on) mtl_archive_want_clear();
#endif
		if (!pipe) { fprintf(stderr, "    gpu: view pipeline (baked): %s\n", SDL_GetError()); SDL_ReleaseGPUShader(gpu(), fs); fs = 0; }
	}
	if (hitch_log() && us_now() - j->t0 > 2000) fprintf(stderr, "    gpu hitch: view variant ready in %.2f ms%s\n", (us_now() - j->t0) / 1e3, j->slot->pending ? " (built by a worker)" : "");
	free(j->src); j->src = 0;
	j->slot->fs = fs; j->slot->pipe = pipe;
	__atomic_store_n(&j->slot->pending, 0, __ATOMIC_RELEASE);
}
/* the pipeline view_pass binds: a cached baked variant (from_depth/vfmt/u's addressing all literal, *baked
 * set so the caller skips the uniform push -- the shader doesn't declare that buffer any more), or, with
 * VIEW_FAST off or any step of building a variant failing, view_pipeline_general at the correct format */
/* A variant missing from the cache was built here, on the render thread, inside the frame: a burst of new views (a menu
 * opening, a new area, a first run of a new binary -- Metal's shader cache cold) stalled the game for seconds, ~60 ms a cold
 * compile. And once the cache was full, a view asked for inside batch_flush (where view passes run) was compiled and thrown
 * away, every frame: Killzone's level rebuilt its ~36 views each frame, 1.4 ms warm and seconds cold (2026-10-19). Now a miss
 * takes a slot at once (evicting the least recently used built one; its pipeline is released after the flush that may still
 * bind it), the build goes to a worker (gpu_async), and the general pipeline -- the same formula, unbaked -- draws meanwhile. */
static SDL_GPUGraphicsPipeline *view_pipeline_for(int from_depth, const ViewU *u, int *baked) {
	*baked = 0;
	SDL_GPUTextureFormat fmt = (SDL_GPUTextureFormat)u->vfmt;
	if (!view_fast_on() || !(SDL_GetGPUShaderFormats(gpu()) & SDL_GPU_SHADERFORMAT_MSL)) return view_pipeline_general(from_depth, fmt);   /* baked variants are MSL text: Vulkan takes the general pipeline */
	uint64_t key = view_variant_hash(from_depth, u);
	for (int i = 0; i < nview_variants; i++) if (view_variants[i].key == key) {
		ViewVariant *v = &view_variants[i]; v->used = ++view_variant_clock;
		if (__atomic_load_n(&v->pending, __ATOMIC_ACQUIRE) || !v->pipe) return view_pipeline_general(from_depth, fmt);   /* building, or its build failed */
		*baked = 1; return v->pipe;
	}
	const char *src = view_msl_variant(u);
	if (!src) return view_pipeline_general(from_depth, fmt);
	SDL_GPUShader *vsh = view_vertex_shader();
	if (!vsh) return view_pipeline_general(from_depth, fmt);
	ViewVariant *slot = 0;
	static int cap = -1; if (cap < 0) { const char *e = getenv("RECOMP_GPU_VIEW_VARIANTS"); cap = e && atoi(e) > 0 && atoi(e) < MAXVIEWVARIANT ? atoi(e) : MAXVIEWVARIANT; }   /* (a smaller cache to test the eviction paths) */
	if (nview_variants < cap) slot = &view_variants[nview_variants++];
	else {
		for (int i = 0; i < nview_variants; i++) if (!__atomic_load_n(&view_variants[i].pending, __ATOMIC_ACQUIRE) && (!slot || view_variants[i].used < slot->used)) slot = &view_variants[i];
		if (!slot || nview_released == MAXVIEWVARIANT) return view_pipeline_general(from_depth, fmt);   /* (every slot building, or the release list full: next time) */
		view_released[nview_released].fs = slot->fs; view_released[nview_released].pipe = slot->pipe; nview_released++;
		slot->fs = 0; slot->pipe = 0;
		if (!batch_flushing) batch_flush("view variant released");   /* (inside a flush: released at its end) */
	}
	slot->key = key; slot->used = ++view_variant_clock; slot->fs = 0; slot->pipe = 0;
	ViewJob vj = { slot, 0, from_depth ? "main0_view_depth" : "main0_view", vsh, (int)fmt, us_now() };
	{	/* RECOMP_GPU_VIEW_COLD=1 (measurement): a unique comment on each variant's text, so Metal's shader cache never has it -- every build a cold compile */
		static int cold = -1; if (cold < 0) cold = getenv("RECOMP_GPU_VIEW_COLD") != 0;
		static unsigned nonce; size_t n = strlen(src) + 64; vj.src = malloc(n);
		if (!vj.src) return view_pipeline_general(from_depth, fmt);
		if (cold) snprintf(vj.src, n, "// cold %u %llu\n%s", ++nonce, (unsigned long long)us_now(), src); else memcpy(vj.src, src, strlen(src) + 1);
	}
	if (gpu_async()) {
		BuildJob bj; memset(&bj, 0, sizeof bj); bj.is_pipe = 2; bj.vj = vj;
		__atomic_store_n(&slot->pending, 1, __ATOMIC_RELEASE);
		if (build_enqueue(&bj)) return view_pipeline_general(from_depth, fmt);
		__atomic_store_n(&slot->pending, 0, __ATOMIC_RELEASE);   /* (no worker: built here) */
	}
	view_variant_build(&vj);
	if (!slot->pipe) return view_pipeline_general(from_depth, fmt);
	*baked = 1;
	return slot->pipe;
}
#define MAXVIEW 32
static TexEntry views[MAXVIEW]; static int nviews;
static void views_release_samplers(void) { for (int i = 0; i < nviews; i++) tex_release_samplers(&views[i]); }
/* v44: a view's GPU bytes (its TexEntry.bytes was never set, so the gpu mem log always read
 * views 0.0 MB): scaled dims x format bpp, mip chain summed. Set at creation/format change. */
static uint64_t view_bytes_of(const TexEntry *v) {
	uint32_t bpp;
	switch ((SDL_GPUTextureFormat)v->vfmt) {
	case SDL_GPU_TEXTUREFORMAT_R8_UNORM: bpp = 1; break;
	case SDL_GPU_TEXTUREFORMAT_R8G8_UNORM: bpp = 2; break;
	case SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT: case SDL_GPU_TEXTUREFORMAT_R32_FLOAT: bpp = 4; break;
	case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT: case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM:
	case SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT: bpp = 8; break;
	case SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT: bpp = 16; break;
	default: bpp = 4; break;   /* RGBA8 family, R11G11B10, depth */
	}
	uint64_t total = 0; uint32_t w = TSX(v, v->width), h = TSY(v, v->height);
	for (int l = 0, n = v->levels > 1 ? v->levels : 1; l < n; l++) { total += (uint64_t)w * h * bpp; w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1; }
	return v->tex ? total : 0;
}
static int no_views(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_GPU_NO_VIEWS") != 0; return v; }   /* RECOMP_GPU_NO_VIEWS=1: the guest-memory path for every render-target read (an A/B check) */
/* which decode the view shader runs for a target's format read by a texture's base format (-1: none known); tex_bpp: the texture's bytes per texel */
static int view_mode(uint32_t tgt_fmt, int tgt_kind, const GfxTexture *tex, uint32_t *tex_bpp, uint32_t swz[4]) {
	uint32_t tb = tgt_fmt & 0xF1800000u, xb = tex->format & 0xff000000u, sw = (tex->format >> 12) & 7;
	*tex_bpp = 4;
	/* gfx_soft.c's apply_swizzle, as component selectors: four-component formats permute, three-component
	 * formats may swap R/B, and one-component formats (U8) place the one value */
	static const uint8_t sw4[8][4] = { {0,1,2,3}, {2,1,0,3}, {3,2,1,0}, {1,2,3,0}, {0,1,2,5}, {2,1,0,5}, {3,2,1,5}, {1,2,3,5} };
	static const uint8_t sw3[2][4] = { {0,1,2,5}, {2,1,0,5} };
	static const uint8_t sw1[8][4] = { {0,4,4,5}, {0,4,4,4}, {0,5,5,5}, {0,0,0,0}, {0,0,0,4}, {0,0,0,5}, {4,4,4,0}, {5,5,5,0} };
	int ncomp = xb == 0x0c000000u || xb == 0x0d000000u || xb == 0x1b000000u || xb == 0x0e000000u ? 4 : xb == 0x19000000u ? 3 : xb == 0x00000000u || xb == 0x09000000u || xb == 0x12000000u || xb == 0x13000000u ? 1 : 0;
	for (int k = 0; k < 4; k++) swz[k] = ncomp == 4 ? sw4[sw][k] : ncomp == 3 ? sw3[sw & 1][k] : ncomp == 1 ? sw1[sw][k] : (uint32_t)k;
	if (tb == 0x01000000u && tgt_kind != TK_F16RAW) {
		static const uint8_t inv_order[4][4] = { {0,1,2,3}, {2,1,0,3}, {3,2,1,0}, {3,0,1,2} };
		uint32_t order = (tgt_fmt >> 20) & 3;
		for (int k = 0; k < 4; k++) if (swz[k] < 4) swz[k] = inv_order[order][swz[k]];
	}
	switch (tb) {
	case 0x80800000u: *tex_bpp = 1; return xb == 0x00000000u ? 5 : -1;                          /* U8 as U8 */
	case 0xB0800000u: *tex_bpp = 2; if (xb != 0x07000000u) return -1;                         /* U8U8 as U8U8: the RGBA8 target's r, g (gfx_soft.c stores R in the
	                                                                                               * low byte and decodes it from there); Killzone's 384x384 depth-pair
	                                                                                               * target, sampled by ~40 draws a frame, came down every frame */
		swz[0] = 0; swz[1] = 1; swz[2] = 4; swz[3] = 5; return 0;
	case 0x60800000u: return xb == 0x0e000000u && !((tgt_fmt >> 20) & 3) ? 0 : -1;             /* U2U10U10U10 as U2U10U10U10, ABGR (kept as RGBA8 here:
	                                                                                               * Gravity Rush's scene target, composited every frame) */
	case 0x40800000u: return view_u16_mode(tgt_fmt, tex->format, tex_bpp);                    /* U16 as U16 (view_u16.h): a U16 surface read as sub-rectangles
	                                                                                               * (a 768x768 atlas read as three 384x384 quadrants) came down whole
	                                                                                               * on every read, ~35 ms a frame */
	case 0x10800000u: return xb == 0x12000000u || xb == 0x13000000u ? 6 : -1;                                        /* F32 as F32 (mode 5's decode at full precision: Uncharted's
	                                                                                               * shadow mask went through guest memory, its lighting read
	                                                                                               * it at 1x and every lit silhouette got a 1x-pixel halo) */
	case 0x01000000u:
		if (tgt_kind == TK_F16RAW) return xb == 0x0c000000u ? 9 : xb == 0x0d000000u ? 10 : -1; /* exact packed halves as U8U8U8U8 / S8S8S8S8 */
		*tex_bpp = 8; return xb == 0x1b000000u ? 0 : -1;                                      /* F16F16F16F16 as F16F16F16F16 */
	case 0x21000000u: return xb == 0x1a000000u ? 1 : -1;                                        /* F11F11F10 as F11F11F10 */
	case 0x31000000u:
		if (xb != 0x19000000u) return -1;                                                        /* SE5M9M9M9 as SE5M9M9M9 */
		if (((tgt_fmt >> 20) & 3) == 1) { uint32_t z = swz[0]; swz[0] = swz[2]; swz[2] = z; }    /* compose the target and texture RGB/BGR orders */
		return 0;
	case 0x41000000u: return xb == 0x9a000000u ? 2 : -1;                                        /* U2F10F10F10 as U2F10F10F10 */
	case 0x11000000u: return xb == 0x0c000000u ? 3 : xb == 0x0d000000u ? 4 : -1;                /* F32F32 as U8U8U8U8 / S8S8S8S8 bytes */
	case 0x00000000u: return xb == 0x0c000000u && view_swz_u8x4(tgt_fmt, swz) ? 0 : -1;       /* U8U8U8U8 as U8U8U8U8 (a sub-rectangle; the exact case binds the target
	                                                                                               * itself), any target swizzle: the selectors composed with the bytes it
	                                                                                               * stores (view_swz.h). ABGR only before: an A8R8G8B8 atlas read as
	                                                                                               * 128x128 tiles came down to guest memory ~13 times a frame, ~90% of
	                                                                                               * the frame time */
	}
	return -1;
}
/* the texture's addressing of the target's memory as a source-pixel mapping (ViewU), or 0 when the layouts don't line up */
static int view_mapping(uint32_t tgt_addr, uint32_t tgt_stride, uint32_t tgt_w, uint32_t tgt_h, int tgt_type, uint32_t tgt_bpp, const GfxTexture *tex, uint32_t tex_bpp, int sx, int sy, ViewU *u) {   /* sx, sy: the source's scale */
	int layout = (tex->u_mode >> 4) & 3;
	if (gfx_texture_levels(tex) != 1) return 0;   /* a mip chain past the view's own level isn't the target's */
	uint32_t swz[4]; memcpy(swz, u->swz, sizeof swz);   /* set by view_mode before this */
	*u = (ViewU){ tex->data - tgt_addr, 0, tgt_stride, tex_bpp, tgt_bpp, 0, tgt_w, tgt_h, { swz[0], swz[1], swz[2], swz[3] }, (uint32_t)sx, (uint32_t)sy, 0, 0 };
	if (layout == 0 && tgt_type == 0) {   /* linear rows over linear rows, at any offset and stride */
		u->tex_stride = (tex->format & 0xfff) ? (tex->format & 0xfff) : ((tex->width + 7u) & ~7u);
		uint64_t end = (uint64_t)u->off_bytes + ((uint64_t)(tex->height - 1) * u->tex_stride + tex->width) * tex_bpp;
		return end <= (uint64_t)tgt_stride * tgt_h * tgt_bpp + tgt_bpp;   /* +1 pixel: a byte view at +4 of an F32F32 target ends one word past it (the shader clamps that read) */
	}
	if (u->off_bytes || tex->height > tgt_h || tex_bpp != tgt_bpp) return 0;
	if (layout == 2 && tgt_type == 1 && ((tex->width + 31u) & ~31u) == tgt_stride) { u->tex_stride = tgt_stride; return 1; }   /* the same 32x32 tiling (the target's width here is its stride, a whole number of tiles): identity */
	if (layout == 1 && tgt_type == 2 && tex->width == tgt_w) { u->tex_stride = tgt_stride; return 1; }   /* the same Morton order over the same square */
	return 0;
}
static TexEntry *view_entry(const GfxTexture *tex, SDL_GPUTextureFormat vfmt, int sx, int sy) {   /* sx, sy: its source's scale */   /* the view's own texture object (vfmt: RGBA32F unless RECOMP_GPU_VIEW_FAST narrowed it; the texture's size), LRU */
	int layout = (tex->u_mode >> 4) & 3;
	for (int i = 0; i < nviews; i++) { TexEntry *v = &views[i]; if (v->addr == tex->data && v->format == tex->format && v->width == tex->width && v->height == tex->height && v->layout == layout && v->sx == sx && v->sy == sy && v->levels <= 1) {
		v->used = ++tex_clock; v->view_frame = gpu_frame_no + 1;   /* v75 idle stamp */
		if (!v->tex || v->vfmt != vfmt) {   /* the same texture now decodes to another format (a depth <-> colour swap over the same memory, or narrow <-> RGBA32F as filtering turns on/off), or v75's idle sweep released it: recreate it */
			if (v->tex) { batch_retire(v->tex, "view format changed"); SDL_ReleaseGPUTexture(gpu(), v->tex); v->tex = 0; }
			v->view_src = 0; v->view_gen = 0;
			SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = vfmt, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
				.width = TSX(v, tex->width), .height = TSY(v, tex->height), .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
			v->tex = SDL_CreateGPUTexture(gpu(), &tci); v->vfmt = vfmt; v->bytes = view_bytes_of(v);
			if (!v->tex) rscale_alloc_failed("target view", TSX(v, tex->width), TSY(v, tex->height));   /* view_render declines: guest-memory decode */
		}
		return v; } }
	TexEntry *v;
	if (nviews < MAXVIEW) v = &views[nviews++];
	else { v = &views[0]; for (int i = 1; i < MAXVIEW; i++) if (views[i].used < v->used) v = &views[i];
		batch_retire(v->tex, "view released");
		if (v->tex) SDL_ReleaseGPUTexture(gpu(), v->tex);
		for (int a = 0; a < 4; a++) for (int b = 0; b < 2; b++) for (int c = 0; c < 3; c++) for (int d = 0; d < 3; d++) if (v->samp[a][b][c][d]) SDL_ReleaseGPUSampler(gpu(), v->samp[a][b][c][d]); }
	memset(v, 0, sizeof *v); v->addr = tex->data; v->format = tex->format; v->width = tex->width; v->height = tex->height; v->layout = layout; v->used = ++tex_clock; v->view_frame = gpu_frame_no + 1; v->vfmt = vfmt; v->sx = (uint8_t)sx; v->sy = (uint8_t)sy;
	SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = vfmt, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
		.width = TSX(v, tex->width), .height = TSY(v, tex->height), .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };   /* the target's scale: a view is the target's pixels */
	v->tex = SDL_CreateGPUTexture(gpu(), &tci);
	if (!v->tex) rscale_alloc_failed("target view", TSX(v, tex->width), TSY(v, tex->height));
	v->bytes = view_bytes_of(v);
	return v;
}
static int view_render(TexEntry *v, SDL_GPUTexture *src, int from_depth, const ViewU *u) {
	if ((SDL_GPUTextureFormat)u->vfmt == SDL_GPU_TEXTUREFORMAT_R32_FLOAT) n_view_r32++;
	else if ((SDL_GPUTextureFormat)u->vfmt == SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT) n_view_rgba32++;
	SDL_GPUGraphicsPipeline *pipe = view_pipeline_general(from_depth, (SDL_GPUTextureFormat)u->vfmt);   /* the pass may bind a baked variant instead (view_pipeline_for); this one must exist on any backend */
	if (!pipe || !v->tex) return 0;
	uint64_t t0 = us_now();
	/* the pass goes into the consuming scene's command buffer (batch_add_view): at its head when its
	 * source is another scene's target (nothing pending writes it, nothing pending sampled this view),
	 * else in draw order, where it sees what the pending draws drew (the scene's own target or depth)
	 * and the draws before it still sample the view as it was -- each was a flush, 19 a frame on Unit
	 * 13's level (bloom pyramid, lighting). RECOMP_GPU_VIEW_HOIST=0: as before, its own command
	 * buffer when no draw is pending (8 a frame there), in draw order otherwise */
	if (!batch_add_view(v->tex, src, from_depth, u)) {
		SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
		view_pass(cmd, v->tex, src, from_depth, u);
		SDL_SubmitGPUCommandBuffer(cmd);
	}
	t_view += us_now() - t0;
	v88c[V88_VIEW_PASS]++; v88c[V88_VIEW_BYTES] += v->bytes;   /* v88 log-only */
	if (from_depth && u->mode == 2) { v88c[V88_SHADOW_PASS]++; v88c[V88_SHADOW_BYTES] += v->bytes; if (u->ident) v88c[V89_SHADOW_IDENT]++; }
	return 1;
}
/* A mipmapped texture whose every level is a GPU colour target: level 0 rows of one, each other level a whole one at the chain's
 * address. Killzone's streak strip is one: the bottom 384x64 of its sRGB 384x192 target, with the four levels its own
 * sceGxmTransferDownscale chain makes (GPU targets since gfx_gpu_transfer_downscale). The guest-memory path below downloaded all
 * five every frame; this copies them into one mipmapped texture on the GPU, again only when one of them has new content. At the
 * targets' render scale (a level is its target's own texels). 0: not that shape, so the paths below take it. */
static TexEntry *mip_view(const GfxTexture *tex, TargetEntry *best, SDL_GPUTexture *l0, uint64_t l0gen) {   /* l0: level 0 from this texture of best's instead (its snapshot), l0gen its generation */
	const int n = gfx_texture_levels(tex);
	if (n < 2 || n > 16 || ((tex->u_mode >> 4) & 3) != 0 || (tex->format & 0xfff) || (tex->format & 0x9F007000u) != 0x0c000000u) return 0;   /* a linear U8U8U8U8 (ABGR) chain at its natural stride, by the texel format's own bits (31, 24-28, 12-14): Killzone samples the strip with a LOD bias and linear mips too (bits 15-23) */
	if (best->kind != TK_U8 && best->kind != TK_U8S) return 0;
	TargetEntry *lv[16]; uint32_t x0 = 0, y0 = 0; uint64_t sig = 1469598103934665603ULL;
	for (int l = 0; l < n; l++) {
		GfxTexture x; gfx_texture_level(tex, l, &x);
		TargetEntry *t = l ? 0 : best;
		for (int i = 0; l && i < ntargets; i++) { TargetEntry *c = &targets[i]; if (c->color && c->addr == x.data && c->width == x.width && c->height == x.height && (!t || c->gen > t->gen)) t = c; }
		if (!t || t->kind != best->kind || t->sx != best->sx || t->sy != best->sy || t->type != 0 || (scene_open && t == scene_entry && !(l == 0 && l0))) return 0;
		if (l == 0) {   /* the texture's rows inside its target, at the target's pitch */
			const uint32_t pitch = 4u * t->width, off = x.data - t->addr;
			if (x.data < t->addr || off % 4u || ((x.width + 7u) & ~7u) != t->width) return 0;
			x0 = off % pitch / 4u; y0 = off / pitch;
			if (x0 + x.width > t->width || y0 + x.height > t->height) return 0;
		}
		lv[l] = t; sig = (sig ^ (l == 0 && l0 ? l0gen : t->gen) ^ (uint64_t)(uintptr_t)t) * 1099511628211ULL;
	}
	const SDL_GPUTextureFormat fmt = kind_format(best->kind);
	TexEntry *v = 0;
	for (int i = 0; i < nviews; i++) { TexEntry *e = &views[i]; if (e->levels == n && e->addr == tex->data && e->format == tex->format && e->width == tex->width && e->height == tex->height && e->sx == best->sx && e->sy == best->sy && e->vfmt == fmt) { v = e; break; } }
	if (!v) {
		if (nviews < MAXVIEW) v = &views[nviews++];
		else { v = &views[0]; for (int i = 1; i < MAXVIEW; i++) if (views[i].used < v->used) v = &views[i];
			batch_retire(v->tex, "view released");
			if (v->tex) SDL_ReleaseGPUTexture(gpu(), v->tex);
			for (int a = 0; a < 4; a++) for (int b = 0; b < 2; b++) for (int c = 0; c < 3; c++) for (int d = 0; d < 3; d++) if (v->samp[a][b][c][d]) SDL_ReleaseGPUSampler(gpu(), v->samp[a][b][c][d]); }
		memset(v, 0, sizeof *v); v->addr = tex->data; v->format = tex->format; v->width = tex->width; v->height = tex->height; v->levels = n; v->vfmt = fmt; v->sx = best->sx; v->sy = best->sy;
		SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = fmt, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
			.width = TSX(v, tex->width), .height = TSY(v, tex->height), .layer_count_or_depth = 1, .num_levels = (Uint32)n, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		v->tex = SDL_CreateGPUTexture(gpu(), &tci);
		if (!v->tex) { rscale_alloc_failed("mip view", TSX(v, tex->width), TSY(v, tex->height)); memset(v, 0, sizeof *v); return 0; }   /* (an empty slot: never matched) */
		v->bytes = view_bytes_of(v);
	}
	if (!v->tex) {   /* v75: idle sweep released it -- recreate (identity/levels kept), content re-copied below via view_gen reset */
		SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = fmt, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
			.width = TSX(v, tex->width), .height = TSY(v, tex->height), .layer_count_or_depth = 1, .num_levels = (Uint32)n, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		v->tex = SDL_CreateGPUTexture(gpu(), &tci);
		if (!v->tex) { rscale_alloc_failed("mip view recreate", TSX(v, tex->width), TSY(v, tex->height)); return 0; }
		v->bytes = view_bytes_of(v); v->view_src = 0; v->view_gen = 0;
	}
	v->used = ++tex_clock; v->view_frame = gpu_frame_no + 1; v->vfilt = tex->min_filter || tex->mag_filter; v->vlinear = best->kind == TK_U8S;
	if (v->view_gen != sig || v->view_src != best) {
		for (int l = l0 ? 1 : 0; l < n; l++) target_sync_for_gpu(lv[l]);   /* (guest memory newer after a CPU write: up first) */
		SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
		if (!cmd) return 0;
		SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
		for (int l = 0; l < n; l++) {
			GfxTexture x; gfx_texture_level(tex, l, &x);
			SDL_GPUTextureLocation from = { .texture = l == 0 && l0 ? l0 : lv[l]->color, .x = l ? 0 : TSX(best, x0), .y = l ? 0 : TSY(best, y0) }, to = { .texture = v->tex, .mip_level = (Uint32)l };
			SDL_CopyGPUTextureToTexture(cp, &from, &to, TSX(v, x.width), TSY(v, x.height), 1, false);
		}
		SDL_EndGPUCopyPass(cp);
		SDL_SubmitGPUCommandBuffer(cmd);   /* (ahead of the pending batch, which samples it: its sources were all written by work already submitted) */
		v->view_gen = sig; v->view_src = best; v->view_depth = 0;
	}
	return v;
}
/* Senran v10 shadow diagnostics: how the last target_view/bind_unit resolved a unit
 * (under the renderer lock, one draw at a time), for the shadow: log line */
static struct { int result; uint32_t dbest_fmt; int view_mode; } last_bind_info;   /* result: 0 guest texture, 1 exact target, 2 colour view, 3 depth view, 4 dummy */
static struct { int result; uint32_t data, fmt, dbest_fmt; int um, vm, mnf, mgf, view_mode; } unit_bind_info[16];
/* the texture's binding when it reads a render target's memory: a view (returned), the target's
 * own colour texture (*exact set, 0 returned: the exact U8U8U8U8 case), or 0 with every overlapping
 * target synced to guest memory for the ordinary decode (no view known for the pair, or disabled) */
static TexEntry *target_view(const GfxTexture *tex, TargetEntry **exact) {
	*exact = 0;
	int snap = 0;   /* the scene's own pixels under the draw: as the scene began (same_region_read) */
	int scene_read = scene_region_read(tex);
	if (scene_read == SCENE_READ_SNAPSHOT) {
		if (scene_snap) snap = 1;
		else if (!scene_entry->self_read) { scene_entry->self_read = 1; fprintf(stderr, "    gpu: target %#x %ux%u read under its own draw (texture %#x %ux%u, draw bounds %d,%d-%d,%d): its scenes start from guest memory\n", scene_entry->addr, scene_entry->width, scene_entry->height, tex->data, tex->width, tex->height, cur_bx0, cur_by0, cur_bx1, cur_by1); }
	}
	/* v91 bind memo: proven non-overlapping at this serial (bind_memo.h).
	 * Only when scene_region_read found nothing (a snapshot read's
	 * self_read side effect must not be skipped); the trace-addr
	 * diagnostic also forces the full scan. */
	{ static int trace_addr_env = -1; if (trace_addr_env < 0) trace_addr_env = getenv("RECOMP_GPU_TRACE_ADDR") != 0;
	if (bind_memo_on() && scene_read == SCENE_READ_NONE && !trace_addr_env) {
		uint32_t memo_fmt;
		if (bind_memo_lookup(bind_memo_tab, bind_serial, tex->data, tex->format, tex->width, tex->height,
		                     tex->u_mode, tex->v_mode, &memo_fmt)) {
			n_bind_memo_hit++;
			last_bind_info.dbest_fmt = memo_fmt; last_bind_info.view_mode = -1; last_bind_info.result = 0;
			return 0;
		}
		n_bind_memo_scan++;
	} }
	uint32_t span = tex_span(tex), xhi = tex->data + (span ? span : 4u * tex->width * tex->height);   /* the bytes it reads (a generous 16 a texel, as before, reached past small textures into the next target) */
	TargetEntry *best = 0; DepthEntry *dbest = 0;
	for (int ti = 0; ti < ntargets; ti++) {   /* the newest target holding the texture's first texel */
		TargetEntry *te2 = &targets[ti]; if (!te2->color) continue;
		GfxTarget tg = target_entry_as_gfx(te2);
		uint32_t thi = te2->addr + (uint32_t)gfx_target_bpp(&tg) * te2->width * te2->height;
		if (tex->data < te2->addr || tex->data >= thi) continue;
		if (!best || te2->gen > best->gen) best = te2;
		te2->sampled = 1;
	}
	const uint32_t xb = tex->format & 0xff000000u;
	const int x8u24 = xb == 0x15000000u;
	/* Senran v10: an F32/F32M texture (0x12/0x13) over a depth surface is that surface's
	 * depth read as floats -- Senran's shadowMap (fmt 0x12005000, 256x256/512x512). Before,
	 * only X8U24 (and U16 of D16) read a depth surface, so the shadow map fell through to
	 * guest memory, which the GPU depth pass never writes (no depth download): stale or
	 * zero depth, the shadow bug Vita3K does not have. Accepted only when the surface's
	 * own format is a float depth plane -- not D16 (0x02444000, U16) and not packed
	 * S8D24 (0x01266000, X8U24), and not fmt 0 (a scratch depth over a colour target's
	 * memory, Unit 13's final pass, never stored: that memory is not depth). */
	const int f32tex = xb == 0x12000000u || xb == 0x13000000u;
	for (int i = 0; i < MAXDEPTHG; i++) {   /* the newest depth surface containing the texture (starting at it, or -- Senran v10 containment -- the texture inside its rows; an X8U24 one in its first two sample rows is the next sample of an MSAA surface's pixel: Killzone reads its 4X pass's depth at +0 and +4) */
		DepthEntry *de = &depthsg[i]; if (!de->tex || !de->key) continue;
		uint32_t dbpp = de->fmt == 0x02444000u ? 2u : 4u;
		uint64_t dbytes = (uint64_t)(de->ds_stride ? de->ds_stride : de->w) * de->h * dbpp;
		int inside = tex->data >= de->key && (uint64_t)(tex->data - de->key) < dbytes;
		if (!inside && !(x8u24 && tex->data > de->key && tex->data - de->key < 8u * de->ds_stride)) continue;
		if (!dbest || de->gen > dbest->gen) dbest = de;
	}
	int d16 = dbest && dbest->fmt == 0x02444000u;   /* a D16 surface, read back as a U16 texture (Unit 13's shadow atlas) */
	int f32depth = dbest && f32tex && !d16 && dbest->fmt != 0x01266000u && (dbest->fmt & 0x00044000u) != 0;
	last_bind_info.dbest_fmt = dbest ? dbest->fmt : 0; last_bind_info.view_mode = -1; last_bind_info.result = 0;
	if (dbest && !f32depth && xb != (d16 ? 0x09000000u : 0x15000000u)) dbest = 0;   /* only an X8U24, a U16 of D16, or (v10) an F32/F32M of a float depth surface reads a depth surface */
	if (!best && !dbest) {   /* v91: cache the negative answer */
		if (bind_memo_on() && scene_read == SCENE_READ_NONE)
			bind_memo_store(bind_memo_tab, bind_serial, tex->data, tex->format, tex->width, tex->height,
			                tex->u_mode, tex->v_mode, last_bind_info.dbest_fmt);
		return 0;
	}   /* (after the filter: a depth surface it ruled out, with no colour target here, went on to read best->kind of a null best -- Uncharted, right after an F2 had dropped every target) */
	int ex = best && best->addr == tex->data && (best->kind == TK_U8 || best->kind == TK_U8S) && (best->format & 0xF1800000u) == 0 && ((best->format >> 20) & 3) == 0
	         && (tex->format & ~0x30000u) == 0x0c000000u && ((tex->u_mode >> 4) & 3) == 0 && tex->width == best->width && tex->height == best->height;   /* (the texture's gamma bits aside: the shader's sRGB masks handle them) */
	{	/* RECOMP_GPU_TRACE_ADDR=hexaddr: a texture over that address -- which target or depth surface it resolves to, every
		 * candidate with its format, size, kind and age (a stale entry over reused memory read in another format) */
		static uint32_t ta = 1; if (ta == 1) { const char *v = getenv("RECOMP_GPU_TRACE_ADDR"); ta = v ? (uint32_t)strtoul(v, 0, 16) : 0; }
		if (ta && ta >= tex->data && ta < xhi) {
			static unsigned said; if (said++ < 200) {
				fprintf(stderr, "gpu trace addr: frame %llu texture %#x fmt %#x %ux%u u%#x v%#x: best target %#x fmt %#x %ux%u kind %d gen %llu%s, depth %#x%s\n", (unsigned long long)gpu_frame_no,
				        tex->data, tex->format, tex->width, tex->height, tex->u_mode, tex->v_mode, best ? best->addr : 0, best ? best->format : 0, best ? best->width : 0, best ? best->height : 0,
				        best ? best->kind : -1, best ? (unsigned long long)best->gen : 0ull, best == scene_entry ? " (the scene's own)" : "", dbest ? dbest->key : 0, snap ? " snap" : "");
				for (int ti = 0; ti < ntargets; ti++) { TargetEntry *t2 = &targets[ti]; if (!t2->color || t2 == best) continue;
					GfxTarget tg = target_entry_as_gfx(t2); uint32_t thi = t2->addr + (uint32_t)gfx_target_bpp(&tg) * t2->width * t2->height;
					if (tex->data < thi && xhi > t2->addr) fprintf(stderr, "gpu trace addr:   also over it: target %#x fmt %#x %ux%u kind %d gen %llu dirty %d/%d\n", t2->addr, t2->format, t2->width, t2->height, t2->kind, (unsigned long long)t2->gen, t2->gpu_dirty, t2->cpu_dirty); }
			}
		}
	}
	const int snap2 = snap && scene_snap == 2 && best == scene_entry && best->snap && !dbest;   /* the starting pixels in the GPU snapshot */
	if (snap && !snap2) { if (scene_snap == 2) snap_to_guest(scene_entry); goto guest; }
	if (best && !dbest && gfx_texture_levels(tex) > 1 && !no_views()) { TexEntry *mv = mip_view(tex, best, snap2 ? best->snap : 0, snap2 ? best->snap_gen : 0); if (mv) { last_bind_info.result = 2; return mv; } }   /* every level a GPU target (the transfer chain's) */
	if (ex && scene_read != SCENE_READ_LIVE && !snap2 && (!dbest || best->gen > dbest->gen) && !getenv("RECOMP_GPU_DEBUG_NO_RTT")) {
		if (best == scene_entry) batch_flush("scene target sampled");   /* sampled while it is the attachment (undefined either way): at least after the draws before it */
		*exact = best; last_bind_info.result = 1; return 0;
	}
	if (!no_views()) {
		ViewU u; TexEntry *v = 0;
		if (dbest && (!best || dbest->gen > best->gen)) {   /* the depth surface's content is the newest over this memory */
			if (f32depth) {   /* the texture's one-component swizzle (view_mode's sw1; Senran 0x12005000 -> RRR1) */
				static const uint8_t sw1[8][4] = { {0,4,4,5}, {0,4,4,4}, {0,5,5,5}, {0,0,0,0}, {0,0,0,4}, {0,0,0,5}, {4,4,4,0}, {5,5,5,0} };
				for (int k = 0; k < 4; k++) u.swz[k] = sw1[(tex->format >> 12) & 7][k];
			} else for (int k = 0; k < 4; k++) u.swz[k] = (uint32_t)k;
			const uint32_t msx = dbest->msx ? dbest->msx : 1u, msy = dbest->msy ? dbest->msy : 1u;
			if (dbest->gpu_newer && view_mapping(dbest->key, dbest->ds_stride, dbest->w * msx, dbest->h * msy, dbest->type, d16 ? 2 : 4, tex, d16 ? 2 : 4, dbest->sx, dbest->sy, &u)) {   /* (the surface's memory: its samples) */
				u.mode = f32depth ? 2u : d16 ? 1u : 0u;   /* mode 2 (v10): F32 depth unquantised; else the quantisation: 16 bits (D16), 24 (X8U24) */
				if (msx > 1 || msy > 1) { u.tgt_w = dbest->w; u.tgt_h = dbest->h; u.ms_x = msx; u.ms_y = msy; }   /* a sample -> the texture's pixel holding it (drawn single-sampled) */
				SDL_GPUTextureFormat vfmt = view_format(1, (int)u.mode, 0, tex->min_filter || tex->mag_filter, u.swz); u.vfmt = (uint32_t)vfmt;
				/* Senran v89/v90 identity depth view (shadow_ident.h has the proof):
				 * srcpix() is the identity for linear-linear AND tiled-tiled pairs
				 * (v89 required linear + integer scale and rejected every Senran
				 * shadowMap bind: ident 0, rej 201653 in Pintar, 148858 in the 1x
				 * Native 60 session), at any quarter-unit scale. Anything else keeps
				 * the general view. Reject reasons are non-exclusive bind counters. */
				{ ShadowIdentIn si = { shadow_ident_on(), vfmt == SDL_GPU_TEXTUREFORMAT_R32_FLOAT,
					{ u.swz[0], u.swz[1], u.swz[2], u.swz[3] }, u.off_bytes,
					u.tex_stride, u.tgt_stride, u.tex_bpp, u.tgt_bpp, msx, msy,
					(int)((tex->u_mode >> 4) & 3), dbest->type,
					tex->width, tex->height, dbest->w, dbest->h, u.tgt_w, u.tgt_h, dbest->sx, dbest->sy, shadow_ident_odd_on() };
				  uint32_t rej = (f32depth && u.mode == 2) ? shadow_ident_reject_mask(&si) : 0xffffffffu;
				  u.ident = rej == 0 && tex->data == dbest->key;
				  if (f32depth && u.mode == 2) {
					if (!u.ident) { v88c[V89_SHADOW_IDENT_REJ]++;
						for (int k = 0; k < SHADOW_IDENT_REJ_N; k++) if (rej & (1u << k)) v88c[V90_SHADOW_REJ0 + k]++;
						static int sample_rej; if (sample_rej < 8) { sample_rej++;
							fprintf(stderr, "    shadow-ident sample reject mask %#x tex %#x fmt %#x %ux%u layout %d surf %#x type %d %ux%u ds_stride %u tex_stride %u tgt_stride %u off %u ms %ux%u scale %dx%d vfmt %d swz %u%u%u%u\n",
							        rej, tex->data, tex->format, tex->width, tex->height, si.tex_layout, dbest->key, dbest->type, dbest->w, dbest->h, dbest->ds_stride, u.tex_stride, u.tgt_stride, u.off_bytes, msx, msy, dbest->sx, dbest->sy, (int)vfmt, u.swz[0], u.swz[1], u.swz[2], u.swz[3]); } }
					else { static int sample_acc; if (sample_acc < 4) { sample_acc++;
						fprintf(stderr, "    shadow-ident sample accept tex %#x %ux%u layout %d surf type %d ds_stride %u stride %u scale %dx%d\n",
						        tex->data, tex->width, tex->height, si.tex_layout, dbest->type, dbest->ds_stride, u.tex_stride, dbest->sx, dbest->sy); } }
				  } }
				v = view_entry(tex, vfmt, dbest->sx, dbest->sy); v->vlinear = 0; v->vrrep = vfmt == SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
				if (v->view_src != dbest || v->view_gen != dbest->zgen || !v->view_depth) {
					if (trace_sync()) fprintf(stderr, "gpu trace: view of depth %#x %ux%u for texture %#x fmt %#x %ux%u u%#x (rebuilt)\n", dbest->key, dbest->w, dbest->h, tex->data, tex->format, tex->width, tex->height, tex->u_mode);
					if (view_render(v, dbest->tex, 1, &u)) { v->view_src = dbest; v->view_gen = dbest->zgen; v->view_depth = 1; } else v = 0;
				} else if (f32depth) {   /* v88 log-only: cached shadow view reused, deduped once per view entry per frame */
					static struct { const TexEntry *v; uint64_t frame; } seen[8]; static int seen_next;
					const uint64_t fr = gpu_frame_no + 1; int dup = 0;
					for (int i = 0; i < 8; i++) if (seen[i].v == v && seen[i].frame == fr) dup = 1;
					if (!dup) { seen[seen_next].v = v; seen[seen_next].frame = fr; seen_next = (seen_next + 1) & 7;
						v88c[V88_SHADOW_REUSE]++; v88c[V88_SHADOW_REUSE_BYTES] += v->bytes; }
				}
				if (v) { last_bind_info.result = 3; last_bind_info.view_mode = (int)u.mode; return v; }
			}
			if (trace_sync()) fprintf(stderr, "gpu trace: no view of depth %#x %ux%u (gpu newer %d, gen %llu) for texture %#x fmt %#x %ux%u u%#x: decoded from guest memory\n", dbest->key, dbest->w, dbest->h, dbest->gpu_newer, (unsigned long long)dbest->gen, tex->data, tex->format, tex->width, tex->height, tex->u_mode);
		} else if (best) {
			uint32_t tex_bpp; int mode = view_mode(best->format, best->kind, tex, &tex_bpp, u.swz);
			GfxTarget tg = target_entry_as_gfx(best);
			/* an sRGB target: the view pass reads decoded values. Mode 0 (U8U8U8U8 as U8U8U8U8, a sub-rectangle) passes them on
			 * -- into an sRGB view texture (re-encoded to the same bytes) or RGBA32F (kept decoded) -- and the draw's shader treats
			 * the view as it treats the target bound directly (bind_unit's sRGB masks). Other reinterpretations read raw bytes,
			 * which an sRGB target cannot provide directly: guest memory. TK_F16RAW's exact UNORM lanes use modes 9/10.
			 * Killzone's streak strip (the bottom 384x64 of an sRGB 384x192 target) went down twice a frame. */
			if (best->kind == TK_U8S && mode != 0) mode = -1;
			if (mode >= 0 && view_mapping(best->addr, best->width, best->width, best->height, best->type, (uint32_t)gfx_target_bpp(&tg), tex, tex_bpp, best->sx, best->sy, &u)) {   /* a TargetEntry's width is the surface stride */
				u.mode = (uint32_t)mode;
				int vfilt = tex->min_filter || tex->mag_filter;
				SDL_GPUTextureFormat vfmt = view_format(0, mode, best->kind, vfilt, u.swz); u.vfmt = (uint32_t)vfmt;
				if (!snap2) target_sync_for_gpu(best);   /* guest memory may hold the newest bytes (a software draw, a replay's restore) */
				v = view_entry(tex, vfmt, best->sx, best->sy); v->vfilt = vfilt; v->vlinear = best->kind == TK_U8S; v->vrrep = vfmt == SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
				const uint64_t want = snap2 ? best->snap_gen : best->gen;   /* (a view of the snapshot: its own generation) */
				if (v->view_src != best || v->view_gen != want || v->view_depth) {
					if (trace_sync()) fprintf(stderr, "gpu trace: view of target %#x fmt %#x %ux%u (mode %d) for texture %#x fmt %#x %ux%u u%#x (rebuilt)\n", best->addr, best->format, best->width, best->height, mode, tex->data, tex->format, tex->width, tex->height, tex->u_mode);
					if (view_render(v, snap2 ? best->snap : best->color, 0, &u)) { v->view_src = best; v->view_gen = want; v->view_depth = 0; } else v = 0;
				}
				if (v) { last_bind_info.result = 2; last_bind_info.view_mode = mode; return v; }
			}
			if (trace_sync()) fprintf(stderr, "gpu trace: no view of target %#x fmt %#x %ux%u type %u for texture %#x fmt %#x %ux%u u%#x: decoded from guest memory\n", best->addr, best->format, best->width, best->height, best->type, tex->data, tex->format, tex->width, tex->height, tex->u_mode);
		}
	}
	if (snap2) snap_to_guest(scene_entry);   /* a snapshot read no view serves: memory as the scene began, below */
	/* the guest-memory path: every overlapping target's GPU content goes to guest memory first, oldest
	 * first (as target_alias_sync) so the newest bytes land last, as in the Vita's memory. In array
	 * order, Uncharted's last-frame composite (U8, 720x408, the first half of the same memory) came down
	 * after this frame's F32F32 G-buffer and its lighting read the old final image as albedo and normals:
	 * ghost copies over the top half of the screen on every frame but the first (Linux, before Vulkan
	 * had views) */
guest:;
	TargetEntry *list[MAXTARGET]; int n = 0;
	for (int ti = 0; ti < ntargets; ti++) {
		TargetEntry *te2 = &targets[ti]; if (!te2->color || !te2->gpu_dirty || (snap && te2 == scene_entry)) continue;   /* (snap: memory holds its starting pixels) */
		GfxTarget tg = target_entry_as_gfx(te2);
		uint32_t thi = te2->addr + (uint32_t)gfx_target_bpp(&tg) * te2->width * te2->height;
		if (tex->data >= thi || xhi <= te2->addr) continue;
		list[n++] = te2;
	}
	for (int a = 1; a < n; a++) for (int b = a; b > 0 && list[b - 1]->gen > list[b]->gen; b--) { TargetEntry *x = list[b]; list[b] = list[b - 1]; list[b - 1] = x; }
	for (int k = 0; k < n; k++) {
		TargetEntry *te2 = list[k];
		if (trace_sync()) fprintf(stderr, "gpu trace: texture %#x fmt %#x %ux%u u%#x is a view of target %#x fmt %#x %ux%u kind %d\n", tex->data, tex->format, tex->width, tex->height, tex->u_mode, te2->addr, te2->format, te2->width, te2->height, te2->kind);
		sync_why = "(texture view)";
		{	/* a small texture in a big plain target: only its rows (target_rows.h) */
			GfxTarget tg = target_entry_as_gfx(te2); uint32_t y0, y1;
			if (!rows_off() && target_raw_ok(te2, &tg) && target_rows_for(te2->addr, 4u * te2->width, te2->height, tex->data, xhi, &y0, &y1)) { uint64_t t0 = us_now(); target_download_rows(te2, y0, y1); t_tsync += us_now() - t0; continue; }
		}
		target_sync_for_cpu(te2);
	}
	return 0;
}

/* a draw's texture `tex` on a stage's unit `unit` (sampler slot `slot` of program `prog`, for the trace) as a
 * binding: render-to-texture first (target_view), else the decoded texture, else a dummy; the units the shader
 * must sRGB-decode / re-encode and those bound at the render scale (snap_fetch) are or-ed into the masks */
static uint8_t unit_sx[16], unit_sy[16];   /* the scale of the target (or view) each of the draw's fragment units samples (0: none) -- snap_fetch's block, tex_srgb word 3 */
static uint32_t snap_scale(uint32_t snap_mask) {   /* the block snap_fetch steps in: its snapped units' target's scale (one word for the draw: they should agree), else any bound target's, else the render scale */
	int pick = -1;
	for (int u = 0; u < 16; u++) if ((snap_mask >> u & 1) && unit_sx[u]) {
		if (pick < 0) pick = u;
		else if (unit_sx[u] != unit_sx[pick] || unit_sy[u] != unit_sy[pick]) { static int said; if (!said++) fprintf(stderr, "    gpu: a draw's snapped reads are of targets at different scales (%gx%g, %gx%g): the first's block for both\n", scale_f(unit_sx[pick]), scale_f(unit_sy[pick]), scale_f(unit_sx[u]), scale_f(unit_sy[u])); }
	}
	for (int u = 0; u < 16 && pick < 0; u++) if (unit_sx[u]) pick = u;
	return pick < 0 ? (uint32_t)rscale_x | (uint32_t)rscale << 16 : (uint32_t)unit_sx[pick] | (uint32_t)unit_sy[pick] << 16;
}
/* A single quad (at most six indices) whose float2 attributes all lie in [0, 1]: a sprite drawn with its whole texture
 * once. Its REPEAT units are sampled CLAMPed: the same texels inside, but at a render scale above 1x the pixels along
 * its edges sample between texel centres, and REPEAT blends in the texture's opposite edge there -- a hairline seam
 * around every tile of a 2D scene (Persona 4 Dancing's story portraits: around each face's eyes and mouth, each its
 * own 128x128 quad over the face, and through the tiled backgrounds). At 1x a pixel centre is a texel centre and the
 * Vita never showed it. RECOMP_GPU_SPRITE_REPEAT=1: REPEAT as the game set it. */
static int g_sprite_clamp;   /* this draw's (gfx_gpu_draw): bind_unit samples REPEAT as CLAMP */
static int sprite_quad(const GfxDraw *d) {
	static int off = -1; if (off < 0) off = getenv("RECOMP_GPU_SPRITE_REPEAT") != 0;
	if (off || !d->count || d->count > 6 || !d->indices || !any_scaled()) return 0;
	int found = 0;
	for (int k = 0; k < d->nattr; k++) {
		const GfxAttr *a = &d->attr[k];
		if (a->format != 9 || a->comps != 2 || a->stream >= 16 || !d->stream[a->stream]) continue;   /* (F32 x2) */
		for (uint32_t i = 0; i < d->count; i++) {
			uint32_t ix = d->index_format ? RD32(d->indices + 4 * i) : RD16(d->indices + 2 * i);
			uint32_t at = d->stream[a->stream] + ix * d->stride[a->stream] + a->offset, w0 = RD32(at), w1 = RD32(at + 4); float f0, f1;
			memcpy(&f0, &w0, 4); memcpy(&f1, &w1, 4);
			if (!(f0 >= -1e-4f && f0 <= 1.0001f && f1 >= -1e-4f && f1 <= 1.0001f)) return 0;
		}
		found = 1;
	}
	{ static int told; if (found && !told++) fprintf(stderr, "    gpu: sprite quads (vprog %#x): REPEAT sampled as CLAMP%s\n", d->vprog, getenv("RECOMP_GPU_SPRITE_NEAREST") ? ", point-sampled" : ""); }
	return found;
}
static void bind_unit(const GfxTexture *tex, int unit, SDL_GPUTextureSamplerBinding *b, uint32_t *srgb_dec, uint32_t *srgb_enc, uint32_t *scaled_units, uint32_t *rrep_units, const char *stage, uint32_t prog, int slot) {
	/* render-to-texture: a texture over memory a GPU scene has rendered into (offscreen
	 * then composite; or, as Unit 13 does, a surface read back in other formats and
	 * layouts -- its F32F32 target sampled as RGBA8 and as a double-width S8S8S8S8 view 4
	 * bytes in). Only when the texture describes exactly the target -- same address and
	 * size, and a format whose texels are the target's RGBA8 texels -- is the GPU's colour
	 * texture sampled directly; otherwise the target is synced to guest memory (in its
	 * declared format, as gfx_soft.c stores it) and the texture decoded from there like
	 * any other, so every reinterpretation reads the real bytes. */
	TargetEntry *src_target = 0; uint64_t tb0 = us_now();
	if (fsr_on() && tex && mv_main_entry && mv_lit && (const void *)scene_entry != mv_lit && (const void *)scene_entry != mv_main_entry && mv_ord > mv_lit_last_ord && tex->data == ((const TargetEntry *)mv_lit)->addr) fsr_run((TargetEntry *)mv_lit);   /* (M4: before the first draw that reads the frame FSR works on, past the scenes that draw it) */
	last_bind_info.result = 0; last_bind_info.dbest_fmt = 0; last_bind_info.view_mode = -1;
	TexEntry *te = (tex && tex->data) ? target_view(tex, &src_target) : 0;   /* render-to-texture: a view, the target itself, or guest memory (see target_view) */
	if (src_target) target_sync_for_gpu(src_target);   /* its newest content may be in guest memory (a software-fallback draw, a replay's restored page): the texture must hold it before being sampled -- sampled stale it was Metal's uninitialised fill, a whole magenta frame */
	if (!te && !src_target && tex && tex->data) te = get_texture(tex);
	if (mv_main_entry && !mv_scene_said && mv_scene_log() && ((const void *)src_target == mv_main_entry || (te && te->view_src == mv_main_entry))) {
		mv_scene_said = 1; fprintf(stderr, "    mv scenes: frame %llu scene %d: draw %u samples the main target (%s, unit %d, %ux%u)\n", (unsigned long long)mv_qframe, mv_scene_no - 1, n_gpu_draws, src_target ? "directly" : "a view", unit, tex->width, tex->height);
	}
	t_bind += us_now() - tb0;
	SDL_GPUTexture *dummy = dummy_texture();
	b->texture = src_target ? src_target->color : te ? te->tex : dummy ? dummy : (scene_entry ? scene_entry->color : 0);
	if (te && te->view_src && te->vrrep && unit >= 0 && unit < 16) *rrep_units |= 1u << unit;   /* Senran v25 */
	if ((src_target || (te && te->view_src)) && unit >= 0 && unit < 16) {
		*scaled_units |= 1u << unit;
		if (stage[0] == 'f') { unit_sx[unit] = src_target ? src_target->sx : te->sx; unit_sy[unit] = src_target ? src_target->sy : te->sy; }
	}
	if (tex && tex->data && unit >= 0 && unit < 16) {   /* sRGB: a gamma texture over plain data decodes in the shader; a non-gamma one over an sRGB target re-encodes what the GPU decoded */
		int tg = GFX_TEX_GAMMA(tex->format) && !tex_wide(tex->format), st = (src_target && src_target->kind == TK_U8S) || (te && te->view_src && te->vlinear);
		if (tg && !st) *srgb_dec |= 1u << unit;
		if (!tg && st) *srgb_enc |= 1u << unit;
	}
	if (trace_sync() && tex) fprintf(stderr, "gpu trace: draw %u %s %#x slot %d unit %d tex %#x fmt %#x %ux%u u%#x -> %s%s\n", n_gpu_draws, stage, prog, slot, unit, tex->data, tex->format, tex->width, tex->height, tex->u_mode, src_target ? "target" : te && te->view_src ? "view" : te ? "texture" : "dummy", te && !te->view_src && tex_wide(tex->format) ? " (wide)" : "");
	const int um = tex ? ((tex->u_mode & 15) == 0 && g_sprite_clamp ? 2 : tex->u_mode & 15) : 2, vm = tex ? ((tex->v_mode & 15) == 0 && g_sprite_clamp ? 2 : tex->v_mode & 15) : 2;   /* (sprite_quad) */
	/* RECOMP_GPU_SPRITE_NEAREST=1: a sprite quad's units point-sampled -- above 1x, the Vita's own 1x look exactly (each
	 * texel a block): no filtering across a layer's edge, so a face's eye and mouth layers meet the face with no hairline */
	static int sp_near = -1; if (sp_near < 0) sp_near = getenv("RECOMP_GPU_SPRITE_NEAREST") != 0;
	const int mnf = tex && g_sprite_clamp && sp_near ? 0 : tex ? tex->min_filter : 0, mgf = tex && g_sprite_clamp && sp_near ? 0 : tex ? tex->mag_filter : 0;
	{ const int bound_levels = (src_target || (te && te->view_src) || !tex || !tex->data) ? 1
	        : ((tex->u_mode >> 4) & 3) == 3 ? gfx_texture_cube_levels(tex) : gfx_texture_levels(tex);
	  b->sampler = te ? tex_sampler(te, mnf, mgf, um, vm, (int)GFX_TEX_MIP_LINEAR(tex->format), bound_levels)
	                : tex_sampler(&textures[0], tex ? tex->min_filter : 0, tex ? tex->mag_filter : 0, tex ? (tex->u_mode & 15) : 2, tex ? (tex->v_mode & 15) : 2, tex ? (int)GFX_TEX_MIP_LINEAR(tex->format) : 0, bound_levels); }
	if (stage[0] == 'f' && unit >= 0 && unit < 16) {   /* Senran v10: for the shadow: log line */
		unit_bind_info[unit].result = src_target ? 1 : te && te->view_src ? last_bind_info.result : te ? 0 : 4;
		unit_bind_info[unit].data = tex ? tex->data : 0; unit_bind_info[unit].fmt = tex ? tex->format : 0;
		unit_bind_info[unit].dbest_fmt = last_bind_info.dbest_fmt; unit_bind_info[unit].view_mode = last_bind_info.view_mode;
		unit_bind_info[unit].um = um; unit_bind_info[unit].vm = vm; unit_bind_info[unit].mnf = mnf; unit_bind_info[unit].mgf = mgf;
	}
}
/* ---------------------------------------------------------------- the draw batch
 * A scene's draws go to the GPU together: gfx_gpu_draw packs each draw's vertex records and indices
 * into the rings as before but only RECORDS the rest (pipeline, viewport, scissor, stencil
 * reference, uniforms, sampler bindings, the draw call); a flush then makes one command buffer --
 * one copy pass (one upload per ring for the whole contiguous range the batch used, plus the LDST
 * windows), the render passes issuing every recorded draw -- and submits it. Acquiring a command
 * buffer, a copy pass, a LOAD/STORE render pass and a submit PER DRAW cost ~15 ms of host time on
 * Unit 13's 654-draw level frame 757 (vertex upload 5.1 + pass 6.5 + submit 2.7 + acquire 0.7);
 * batched, the same work is ~2 ms in 10 command buffers, one per scene.
 * Inside the command buffer, two things end the scene's render pass and start another with LOAD
 * ops, in draw order: a FRAGCOLOR draw (the copy of the colour target it samples is taken in a copy
 * pass between the two) and a view built from a texture a pending draw wrote (target_view: Unit 13's
 * bloom pyramid samples each level of its atlas while drawing the next; its lighting pass samples
 * its own depth as X8U24) -- the view's own pass goes between the two.
 * A flush comes at the end of a scene and before anything outside the command buffer that reads what
 * the pending draws write or rewrites what they sample, since a command buffer submitted later runs
 * later: a download or an upload of the scene's target (a software fallback, a guest write over it),
 * the scene's target sampled directly, a texture re-uploaded or released while a pending draw binds
 * it, a ring wrap (then the submitted scene buffers' fences are waited for: see ring_fences_wait), RECOMP_GFX_CHECK (it compares
 * every draw's own result), present and sync. RECOMP_GPU_STATS's "gpu batch" line counts each. */
typedef struct {
	PipeEntry *pipe; uint8_t stencil_ref; int indexed, nsbuf, ntsb;
	SDL_GPUViewport vp; SDL_Rect sc;
	uint32_t vring_off, vbytes, iring_off, nidx, first_vertex;   /* this draw's region of each ring (bytes) */
	uint32_t ibytes; int isize; SDL_GPUBuffer *ibuf; SDL_GPUBuffer *vbuf; /* v102 stage 2 vertex bundle, 0 = vertex ring */   /* v99: persistent mapped index buffer, 0 = index ring */   /* its index ring region's size (a multiple of 4) and the index element size (2 or 4; the GPU-side fetch draws the game's 16-bit indices as they are) */
	int wring, fwring;   /* binds the LDST window ring in the vertex/fragment stage (its windows: placed when the draw is recorded) */
	SDL_GPUTextureSamplerBinding tsb[25];   /* the program's samplers (16), the framebuffer copy, the fragment LDST targets (8) */
	SDL_GPUTextureSamplerBinding vtsb[16]; int nvtsb;   /* the vertex program's textures (GfxDraw.vtex) */
	UsseDrawUniforms vu, fu;
	int qslot;   /* a visibility query (vis_query_add): its counter in qbuf, -1 for a real draw */
	int hud, hud_large, hud_native; float hud_b[4];   /* a HUD draw (hud_classify) and where it lands (NDC: min x, max x, min y, max y): hud_layout narrows its vp at the flush */
	uint8_t mv;   /* drawn again in the motion pass (RECOMP_MV: an opaque, depth-writing draw of the main scene) */
	uint8_t mix; SDL_Rect mix_box; float mix_area;
	uint8_t sub3d, sub3d_why;   /* Senran v116/v117: SUB3D_UI / SUB3D_3D / SUB3D_BLOCK (sub3d.h), recorded at draw time */
	uint8_t half, fx_parity, mob_pct; uint16_t half_block;   /* vc217: HALF_MOB/HALF_FX tag, fx_parity dead since parity thinning was removed (always 0, kept for struct shape), mob_res_pct recorded at tag time (HALF_MOB only), HALF_B_* blockers */   /* Senran v13 mixed-resolution candidate and its extent in scene texels + area in screens (v14: the flush only runs a group whose saving beats seed+composite) */
	UsseDrawUniforms pvu;   /* the motion pass's second uniform block: vu with the same draw's SA of the previous frame (mv_prev) */
} BatchDraw;
/* between draws pos-1 and pos: the FRAGCOLOR copy of src into dst (view 0; the region (x, y, w, h): the draw's
 * scissor rectangle, all its fragments can read), or a view pass of src into dst (hoisted: a view of another
 * scene's target, put at pos 0 ahead of the scene's first render pass -- see batch_add_view). Kept sorted by pos. */
typedef struct { int pos, view, from_depth, hoisted, job, fetch, drop; SDL_GPUTexture *src, *dst; uint32_t x, y, w, h, dst_w, dst_h; ViewU u; } BatchEvent;   /* dst_w/h (v86): dst's size, for the full-rect fetch DONT_CARE test (0: unknown) */   /* fetch: a FRAGCOLOR copy (coalescable, fetch_coalesce); drop: merged into an earlier copy */   /* job: a FRAGCOLOR copy's extent still being measured (fjobs[job - 1], fetch_join) */
static struct {
	BatchDraw *d; int n, cap;
	BatchEvent *ev; int nev, evcap;
	SDL_GPUTexture *color, *depth; uint32_t base; /* guest display-buffer address of color (scene_target.data at first draw) */
	int clear_ds, debug_clear; float clear_z; uint8_t clear_s;
	int nhud;   /* HUD draws in the batch (Senran v11 early flush must not split their layout group) */
	uint32_t gw, gh, vw, vh; uint8_t gsx, gsy, gkind;   /* gsx/gsy quarter units */ uint8_t presented, movie;   /* v117 vw/vh: visible guest size (gw is the stride) */   /* v116: scene class at its first draw (sub3d gates) */   /* Senran v13: the scene target's guest size, texels a guest pixel and colour kind, for the flush's mix groups (batch.color alone doesn't carry them) */
	int nq; uint32_t qaddr[256]; uint8_t qset[256];   /* the batch's visibility queries: slot k counts into guest word qaddr[k] */
	SDL_GPUTexture *mv; int mv_clear;   /* the scene's motion target (RECOMP_MV) and whether its pass clears it first */
} batch;
static uint64_t t_flush;   /* every flush's time, counted into t_total by batch_flush itself wherever it happens (gfx_gpu_draw leaves the nested ones out of its own) */
static uint32_t n_batch_additive;   /* this frame's FRAGCOLOR draws blended ONE/ONE instead of copied (gfx_gpu_draw) */
static uint32_t n_fetch_narrowed;   /* this frame's FRAGCOLOR copies narrowed to their draw's extent (fetch_narrow) */
static uint32_t n_batch_cmd, n_batch_pass, n_batch_draws, n_batch_fetch, n_batch_views, n_views_hoisted, n_views_inorder, n_views_alone;
static uint32_t n_view_r32, n_view_rgba32;   /* Senran v25: view passes by destination format */   /* the view passes: at the head of the scene's command buffer, in draw order (a render-pass split), in their own command buffer (RECOMP_GPU_VIEW_HOIST=0) */
static struct { const char *why; uint32_t n; } flush_why[16]; static int n_flush_why;
/* A FRAGCOLOR copy narrowed to the pixels its draw can cover. The copy's bytes were the cost, not the pass split: at 2x and
 * 32:9 Killzone's ~130 copies a frame took 5 ms of a 12.6 ms median frame (7.8 ms with 1x1 copies, the same 750 frames), and
 * its FRAGCOLOR draws cover 0.1-1.5% of the target (a decal, a lit sprite) while each copied its whole scissor. The extent
 * is the draw's own vertex program run on the CPU over every distinct vertex (gfx_bounds_prepare/run/result, cached),
 * mapped as gfx_soft.c maps it, plus a guest pixel each side. The runs go to RECOMP_FETCH_BBOX_THREADS workers (half the
 * logical processors, 1 to 4: a Steam Deck's 8 give 4; 0 on the render thread), at ~2.5 us a vertex too slow for it, and the flush that issues the copies waits for them
 * (fetch_join). Anything it can't be sure of keeps the whole scissor: more than RECOMP_FETCH_BBOX_MAX indices (384; 0
 * never narrows), a vertex behind the eye, a program beyond the interpreter, vertex textures (a GPU target's guest bytes
 * may be stale) and HUD draws (hud_layout moves them at the flush). */
#define FN_JOBS 1024
static struct FetchJob {
	GfxBoundsJob *j; int ready;   /* ready: gfx_bounds_run is done (or the result was cached) */
	int vset, vdis; float xoff, xscale, yoff, yscale; uint32_t vw, h; int sx0, sy0, sx1, sy1, kx, ky;   /* the draw's viewport and scissor (guest pixels), the scene's render scale */
} fjobs[FN_JOBS];
static int fn_n, fn_next, fn_done, fn_threads = -1;
static pthread_mutex_t fn_m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t fn_work = PTHREAD_COND_INITIALIZER, fn_fin = PTHREAD_COND_INITIALIZER;
static void *fn_worker(void *arg) {
	(void)arg;
	thread_place_little_2big("fetch-bounds workers");   /* vc215: created by aq_worker, inherited its big core; bounds jobs run parallel on little cores instead (dynamic 2-big only) */
	pthread_mutex_lock(&fn_m);
	for (;;) {
		while (fn_next >= fn_n) pthread_cond_wait(&fn_work, &fn_m);
		struct FetchJob *f = &fjobs[fn_next++];
		pthread_mutex_unlock(&fn_m);
		gfx_bounds_run(f->j);
		pthread_mutex_lock(&fn_m);
		f->ready = 1; fn_done++; pthread_cond_signal(&fn_fin);
	}
	return 0;
}
static void fetch_apply(struct FetchJob *f, BatchEvent *e) {
	float b[6];
	if (!gfx_bounds_result(f->j, b)) return;
	float x[2], y[2];
	for (int k = 0; k < 2; k++) {
		float nx = b[k], ny = b[2 + k];
		if (f->vset && f->vdis) { x[k] = nx; y[k] = ny; }
		else if (f->vset) { x[k] = f->xoff + f->xscale * nx; y[k] = f->yoff + f->yscale * ny; }
		else { x[k] = (nx + 1) * 0.5f * (float)f->vw; y[k] = (1 - ny) * 0.5f * (float)f->h; }
	}
	float fx0 = floorf(fminf(x[0], x[1])) - 1, fx1 = ceilf(fmaxf(x[0], x[1])) + 1, fy0 = floorf(fminf(y[0], y[1])) - 1, fy1 = ceilf(fmaxf(y[0], y[1])) + 1;
	if (!(fx0 < fx1 && fy0 < fy1)) return;   /* (a NaN) */
	int x0 = fx0 > f->sx0 ? (int)fx0 : f->sx0, x1 = fx1 < f->sx1 ? (int)fx1 : f->sx1, y0 = fy0 > f->sy0 ? (int)fy0 : f->sy0, y1 = fy1 < f->sy1 ? (int)fy1 : f->sy1;
	if (x1 <= x0 || y1 <= y0) { x0 = f->sx0; y0 = f->sy0; x1 = x0 + 1; y1 = y0 + 1; }   /* off screen: draws nothing, a token copy keeps the event */
	e->x = (uint32_t)scaled_coord(x0, f->kx); e->y = (uint32_t)scaled_coord(y0, f->ky); e->w = (uint32_t)(scaled_coord(x1, f->kx) - (int)e->x); e->h = (uint32_t)(scaled_coord(y1, f->ky) - (int)e->y);   /* kx/ky quarter units, endpoints rounded alike */
	n_fetch_narrowed++;
}
static void fetch_narrow(const GfxDraw *d, const ShaderEntry *vs, BatchEvent *e, uint32_t vw, int sx0, int sy0, int sx1, int sy1) {
	static int lim = -1; if (lim < 0) { const char *v = getenv("RECOMP_FETCH_BBOX_MAX"); lim = v ? atoi(v) : 384; if (lim > GFX_BOUNDS_MAX) lim = GFX_BOUNDS_MAX; }
	if (fn_threads < 0) {
		const char *v = getenv("RECOMP_FETCH_BBOX_THREADS"); int nc = plat_cpu_count() / 2; fn_threads = v ? atoi(v) : nc < 1 ? 1 : nc > 4 ? 4 : nc;
		for (int i = 0; i < fn_threads; i++) { pthread_t t; if (pthread_create(&t, 0, fn_worker, 0)) { fn_threads = i; break; } pthread_detach(t); }
	}
	if (!d->count || d->count > (uint32_t)lim || vs->nsmp || fn_n >= FN_JOBS) return;
	struct FetchJob *f = &fjobs[fn_n];   /* (fn_n moves only here and in fetch_join, both the render thread's) */
	if (!f->j && !(f->j = gfx_bounds_job_new())) return;
	int r = gfx_bounds_prepare(f->j, d);
	if (!r) return;
	f->vset = d->viewport_set; f->vdis = d->viewport_disabled; f->xoff = d->vp_xoff; f->xscale = d->vp_xscale; f->yoff = d->vp_yoff; f->yscale = d->vp_yscale;
	f->vw = vw; f->h = scene_entry->height; f->sx0 = sx0; f->sy0 = sy0; f->sx1 = sx1; f->sy1 = sy1; f->kx = scene_sx; f->ky = scene_sy;
	if (r == 2 || !fn_threads) { if (r == 1) gfx_bounds_run(f->j); fetch_apply(f, e); return; }   /* cached, or no workers: now */
	f->ready = 0; e->job = fn_n + 1;
	pthread_mutex_lock(&fn_m); fn_n++; pthread_cond_signal(&fn_work); pthread_mutex_unlock(&fn_m);
}
static void fetch_join(void) {   /* (batch_flush, before it issues the copies) every queued run done, each event its extent */
	if (!fn_n) return;
	pthread_mutex_lock(&fn_m); while (fn_done < fn_n) pthread_cond_wait(&fn_fin, &fn_m); pthread_mutex_unlock(&fn_m);
	for (int i = 0; i < batch.nev; i++) if (batch.ev[i].job) { fetch_apply(&fjobs[batch.ev[i].job - 1], &batch.ev[i]); batch.ev[i].job = 0; }
	pthread_mutex_lock(&fn_m); fn_n = fn_next = fn_done = 0; pthread_mutex_unlock(&fn_m);
}
static int batch_uses(SDL_GPUTexture *tex) {
	if (!tex) return 0;
	for (int i = 0; i < batch.n; i++) for (int k = 0; k < batch.d[i].ntsb; k++) if (batch.d[i].tsb[k].texture == tex) return 1;
	for (int i = 0; i < batch.n; i++) for (int k = 0; k < batch.d[i].nvtsb; k++) if (batch.d[i].vtsb[k].texture == tex) return 1;
	for (int i = 0; i < batch.nev; i++) if (batch.ev[i].src == tex || batch.ev[i].dst == tex) return 1;
	return 0;
}
static int batch_uses_pipe(const PipeEntry *p) { for (int i = 0; i < batch.n; i++) if (batch.d[i].pipe == p) return 1; return 0; }
static void batch_retire(SDL_GPUTexture *tex, const char *why) { if (tex && (batch.n || batch.nev) && batch_uses(tex)) batch_flush(why); }
static void pass_count_upload(void) { if (pass_count_on() && batch.n) pc_upload(&pass_count); }
static BatchDraw *batch_add(void) {
	if (batch.n == batch.cap) {   /* Senran v36: checked growth; on OOM flush and reuse the capacity */
		int nc = batch.cap ? 2 * batch.cap : 256;
		BatchDraw *nd = realloc(batch.d, (size_t)nc * sizeof *nd);
		if (nd) { batch.d = nd; batch.cap = nc; }
		else { oom_log("batch draws", (size_t)nc * sizeof *nd); if (batch.cap) batch_flush("out of memory"); else abort(); }
	}
	BatchDraw *b = &batch.d[batch.n++]; b->ibuf = 0; b->vbuf = 0; b->hud = 0; b->hud_native = 0; b->mix = 0; b->sub3d = SUB3D_UI; b->sub3d_why = SUB3D_B_NONE; b->half = HALF_NONE; b->fx_parity = 0; b->mob_pct = 0; b->half_block = 0; b->mix_box = (SDL_Rect){0, 0, 0, 0}; b->mix_area = 0;   /* Senran v25: no stale scissor/mix extent from a reused slot */
	return b;
}
static BatchEvent *batch_event(void) {
	if (batch.nev == batch.evcap) {   /* Senran v36: checked growth, as batch_add */
		int nc = batch.evcap ? 2 * batch.evcap : 64;
		BatchEvent *ne = realloc(batch.ev, (size_t)nc * sizeof *ne);
		if (ne) { batch.ev = ne; batch.evcap = nc; }
		else { oom_log("batch events", (size_t)nc * sizeof *ne); if (batch.evcap) batch_flush("out of memory"); else abort(); }
	}
	BatchEvent *e = &batch.ev[batch.nev++]; memset(e, 0, sizeof *e); e->pos = batch.n;
	return e;
}
/* view_render's pass, into whichever command buffer: the full-screen triangle decoding src into dst */
static void view_pass(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *dst, SDL_GPUTexture *src, int from_depth, const ViewU *u) {
	SDL_GPUColorTargetInfo ct = { .texture = dst, .load_op = SDL_GPU_LOADOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE };
	SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &ct, 1, 0);
	if (pass_count_on()) pc_other_pass(&pass_count);
	int baked = 0; SDL_GPUGraphicsPipeline *ip = (from_depth && u->ident) ? view_pipeline_ident() : 0;   /* v89 identity depth view; 0 = general below */
	if (from_depth && u->ident) v88c[ip ? V90_SHADOW_PIPE_USED : V90_SHADOW_PIPE_FALLBACK]++;   /* v90: proof the ident pipeline really ran */
	SDL_BindGPUGraphicsPipeline(rp, ip ? ip : view_pipeline_for(from_depth, u, &baked));   /* RECOMP_GPU_VIEW_FAST: a per-view baked pipeline (no uniform buffer -- u is baked into it) or the general one at u's format */
	if (ip) baked = 1;   /* ident shader declares no uniform buffer */
	SDL_GPUTextureSamplerBinding b = { src, nearest_sampler() }; SDL_BindGPUFragmentSamplers(rp, 0, &b, 1);
	if (!baked) SDL_PushGPUFragmentUniformData(cmd, 0, u, sizeof *u);
	SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
	SDL_EndGPURenderPass(rp);
}
/* ---------------------------------------------------------------- GXM transfers on the GPU
 * sceGxmTransferDownscale (gxm_sony.c) runs on the CPU over guest memory, so a source the GPU drew had to come down first (a
 * fence wait on all the GPU work queued so far, then a download), and the destination went back up as a texture at its next
 * use. Killzone downscales its streak strip (the bottom 384x64 of an sRGB 384x192 target) four times a frame, each level the
 * next one's source. On a discrete GPU (the RTX laptop, Windows) that first download was 4.3 ms a frame, 42 s of a 7-minute
 * session (2026-10-23). When the source is a plain U8U8U8U8 colour target holding the rows whole, the box filter runs on the
 * GPU instead (the view shader's modes 7 and 8, on the stored bytes as the hardware's is). The destination becomes a GPU target
 * over its memory, at the source's render scale: the next level's source, and what later draws sample (target_view).
 * Guest memory under it is behind until something reads it there: readback_enqueue's rule as for a scene's target (a small
 * one read back a frame later, a sampled one watched), a CPU write's download, a capture (which takes the CPU path).
 * Byte-exact on Metal and Vulkan (RECOMP_GPU_TRANSFER_CHECK=1). On by default with Vulkan, with the snapshot (gpu_snap_on):
 * the two together took the last fence wait out of Killzone's frame, windowed at 3x and 21:9 on the RTX laptop 43 -> 55 fps
 * (2026-10-26; on 2026-10-23 the frame rate hadn't moved, with vsync's stall and the flare waits still in it). Their extra
 * resource churn made SDL crash in the window thread's submit until that thread took the renderer's lock too (window.c).
 * RECOMP_GPU_TRANSFER=0|1 picks. Returns 0 for the CPU path to do it. */
int gfxcap_active(void);   /* gfx_capture.c */
static int gpu_vulkan(void) { static int v = -1; if (v < 0) { if (!gpu()) return 0; const char *dv = SDL_GetGPUDeviceDriver(gpu()); v = dv && !strcmp(dv, "vulkan"); } return v; }   /* (not cached before the device exists) */
static int gpu_transfer_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_GPU_TRANSFER"); v = e && *e ? *e != '0' : gpu_vulkan(); } return v; }
int gfx_gpu_transfer_downscale(uint32_t src, uint32_t sw, uint32_t sh, uint32_t sstride, uint32_t dst, uint32_t dstride) {
	if (!gpu() || !gpu_transfer_on() || gfxcap_active()) return 0;
	static int trace = -1; if (trace < 0) trace = getenv("RECOMP_GPU_TRANSFER_TRACE") != 0;   /* RECOMP_GPU_TRANSFER_TRACE=1: why a transfer stayed on the CPU */
#define DECLINE(why) do { if (trace) fprintf(stderr, "gpu transfer: downscale %ux%u %#x -> %#x stays on the CPU: %s\n", sw, sh, src, dst, why); return 0; } while (0)
	const uint32_t dw = sw / 2, dh = sh / 2;
	if (!dw || !dh || sstride % 4 || dstride != 4 * dw) DECLINE("its strides");   /* (a wider destination row: the pass would write the bytes past the rectangle too) */
	TargetEntry *s = 0;   /* the newest plain U8U8U8U8 colour target holding the source rows whole, at its own pitch */
	for (int i = 0; i < ntargets; i++) {
		TargetEntry *t = &targets[i];
		if (!t->color || t->type != 0 || (t->kind != TK_U8 && t->kind != TK_U8S) || (t->format & 0xF1800000u) || ((t->format >> 20) & 3)) continue;
		const uint32_t pitch = 4u * t->width; if (sstride != pitch || src < t->addr) continue;
		const uint32_t off = src - t->addr, x0 = off % pitch / 4u, y0 = off / pitch;
		if (off % 4u || x0 + sw > t->width || y0 + sh > t->height) continue;
		if (!s || t->gen > s->gen) s = t;
	}
	if (!s) {
		if (trace) for (int i = 0; i < ntargets; i++) { TargetEntry *t = &targets[i]; if (t->color && src >= t->addr && src < t->addr + 4u * t->width * t->height) fprintf(stderr, "gpu transfer:   over target %#x fmt %#x %ux%u kind %d type %u\n", t->addr, t->format, t->width, t->height, t->kind, t->type); }
		DECLINE("no plain U8U8U8U8 target holds the source");
	}
	if (scene_open && s == scene_entry) DECLINE("its source is the scene being drawn");
	if (dst < s->addr + 4u * s->width * s->height && dst + dstride * dh > s->addr) DECLINE("in place");   /* (in place, or into the scene being drawn: the CPU path's order) */
	GfxTarget dt = { dst, s->format, dw, dh, dw, 0 };
	TargetEntry *d = get_target(&dt);
	if (!d || (scene_open && d == scene_entry) || d->sx != s->sx || d->sy != s->sy || d->kind != s->kind) DECLINE("its destination target (scale, kind)");
	SDL_GPUGraphicsPipeline *p = view_pipeline_general(0, kind_format(d->kind));
	if (!p) DECLINE("no view pipeline");
	batch_flush("transfer");   /* the pending draws (which may write the source, or sample the destination as it was) first */
	target_sync_for_gpu(s);
	ViewU u = {0}; u.off_bytes = src - s->addr; u.tgt_stride = u.tgt_w = s->width; u.tgt_h = s->height; u.mode = s->kind == TK_U8S ? 8u : 7u;
	u.scale = s->sx; u.scale_y = s->sy; u.vfmt = (uint32_t)kind_format(d->kind);
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
	if (!cmd) return 0;
	SDL_GPUColorTargetInfo ct = { .texture = d->color, .load_op = SDL_GPU_LOADOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE };
	SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &ct, 1, 0);
	if (pass_count_on()) pc_other_pass(&pass_count);
	SDL_BindGPUGraphicsPipeline(rp, p);
	SDL_GPUTextureSamplerBinding b = { s->color, nearest_sampler() }; SDL_BindGPUFragmentSamplers(rp, 0, &b, 1);
	SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof u);
	SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
	SDL_EndGPURenderPass(rp);
	SDL_SubmitGPUCommandBuffer(cmd);
	d->cpu_dirty = 0; d->gpu_dirty = 1; d->gen = ++write_clock; d->prev_drawn_frame = d->drawn_frame; d->drawn_frame = gpu_frame_no; d->used = ++target_clock;
	readback_enqueue(d);
	return 1;
#undef DECLINE
}
/* A view pass recorded into the scene's command buffer. One sourced from the scene's own colour target or
 * depth surface goes in draw order (after the pending draws, which write it, before the draw that reads
 * the view: a render-pass split). One sourced from another scene's target is HOISTED to the head of the
 * command buffer, before the scene's first render pass: nothing pending writes its source (a batch holds
 * one scene's draws, all into the scene's attachments; an upload of the source flushes first, as its
 * src is pending -- batch_uses; a guest write only marks the target cpu_dirty) and nothing pending
 * sampled this view with older content (a view is rebuilt only when its source's gen changed, and a
 * pending draw that bound it keeps it in draw order below) -- so the pass reads the same data, writes
 * the same texture and runs in the same order relative to the scene that produced the source (already
 * submitted) as a pass in its own command buffer or a split would: byte-identical, without the
 * standalone command buffer (8 a frame on Unit 13's level) or the split's store and load of the
 * attachments at the render scale (2 a frame, its lighting scene's shadow mask and SSAO views).
 * Returns 0 only with RECOMP_GPU_VIEW_HOIST=0 and no pending draw: view_render then submits its own. */
static int view_hoist(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_GPU_VIEW_HOIST"); v = !(e && *e == '0'); } return v; }
static int batch_add_view(SDL_GPUTexture *dst, SDL_GPUTexture *src, int from_depth, const ViewU *u) {
	int self = scene_entry && (src == scene_entry->color || (scene_target.depth && src == scene_entry->depth));   /* (scene_entry, not batch.color/depth: those are set by the first recorded draw) */
	int hoist = view_hoist() && !self && !batch_uses(dst);
	if (!view_hoist() && !batch.n) { n_views_alone++; n_batch_views++; return 0; }
	BatchEvent *e = batch_event(); e->view = 1; e->dst = dst; e->src = src; e->from_depth = from_depth; e->u = *u;
	if (hoist) {   /* to the front, after the pos-0 events already there (in-order views of a scene without a draw yet, an earlier hoisted view): the list stays sorted by pos */
		int k = 0; while (k < batch.nev - 1 && batch.ev[k].pos == 0) k++;
		if (k < batch.nev - 1) { BatchEvent tmp = *e; memmove(&batch.ev[k + 1], &batch.ev[k], (size_t)(batch.nev - 1 - k) * sizeof *e); batch.ev[k] = tmp; e = &batch.ev[k]; }
		e->pos = 0; e->hoisted = 1; n_views_hoisted++;
	} else n_views_inorder++;
	n_batch_views++;
	return 1;
}
static int fence_stats_on(void); static void fence_mark(int kind);   /* kind: 0 scene, 1 present, 2 window (below) */   /* RECOMP_GPU_FENCE_STATS (defined before apply_render_scale, below) */
static char fm_tag[320];   /* RECOMP_GPU_FENCE_TRACE: the tag of the next fence mark, what the command buffer held (batch_flush fills it) */
/* the batch's HUD draws, laid out (at its flush: all of a scene's are known by then). Each draw is narrowed k times about
 * an anchor its group decides: a draw mostly (60%) inside another's box joins that one (the minimap's compass letter, an
 * icon on a banner); a group reaching the outer 6% of the screen keeps its distance from that edge, and so does a group
 * next to one that does (the Valor icon, its rank, the balance's symbol and digits, the labels above them: separate
 * draws side by side); a small
 * group about the centre keeps the centre (the crosshair's ticks); any other keeps its own centre -- objective markers
 * are drawn where the game projects their target (with the widened camera), so they stay on it. 16:9: the edge groups
 * close in to a centred 16:9 frame (their anchor the centre), the rest as in edges. */
static void hud_layout(void) {
	if ((cpu_lean() & 8) && !batch.nhud) return;   /* v72: no HUD draws, no batch scan */
	const float k = window_aspect_widen();
	int idx[256], n = 0;
	for (int i = 0; i < batch.n && n < 256; i++) if (batch.d[i].hud && batch.d[i].hud_native && !(batch.d[i].hud_large && batch.n >= 200)) idx[n++] = i; /* v78: large 2D native only title/menu-light scenes */
	if (!n || k < 1.01f) return;
	int par[256]; float g[256][4];
	for (int a = 0; a < n; a++) {   /* containment: the largest earlier draw holding 60% of this one's box -- a panel's contents
		 * come after it; what was drawn before is behind it (Uncharted's main-menu labels under a dialog, which went with it) */
		const float *A = batch.d[idx[a]].hud_b; float areaA = (A[1] - A[0]) * (A[3] - A[2]), best = 0; par[a] = a;
		for (int c = 0; c < a; c++) {
			const float *C = batch.d[idx[c]].hud_b; float areaC = (C[1] - C[0]) * (C[3] - C[2]);
			if (areaC <= areaA || areaC <= best) continue;
			float ix = fminf(A[1], C[1]) - fmaxf(A[0], C[0]), iy = fminf(A[3], C[3]) - fmaxf(A[2], C[2]);
			if (ix > 0 && iy > 0 && ix * iy >= 0.6f * areaA) { par[a] = c; best = areaC; }
			else if (areaA <= 0 && A[0] >= C[0] && A[1] <= C[1] && A[2] >= C[2] && A[3] <= C[3]) { par[a] = c; best = areaC; }   /* (a degenerate box: a point or a line inside) */
		}
	}
	for (int a = 0; a < n; a++) { int r = a, guard = 0; while (par[r] != r && guard++ < 256) r = par[r]; par[a] = r; }
	for (int a = 0; a < n; a++) if (par[a] == a) memcpy(g[a], batch.d[idx[a]].hud_b, sizeof g[a]);
	for (int a = 0; a < n; a++) if (par[a] != a) { const float *A = batch.d[idx[a]].hud_b; float *G = g[par[a]];
		G[0] = fminf(G[0], A[0]); G[1] = fmaxf(G[1], A[1]); G[2] = fminf(G[2], A[2]); G[3] = fmaxf(G[3], A[3]); }
	/* a panel drawn as two halves meeting at the centre line is one group (Uncharted's dialogs: two mirrored quads, each
	 * reaching past its screen edge with transparent margin -- anchored to their edges, the dialog split in two on an
	 * ultrawide, its buttons with it; captures frame_1074 and frame_1853, 2026-10-22) */
	for (int a = 0; a < n; a++) if (par[a] == a) for (int c = 0; c < n; c++) if (c != a && par[c] == c) {
		const float *A = g[a], *C = g[c], hmin = fminf(A[3] - A[2], C[3] - C[2]), oy = fminf(A[3], C[3]) - fmaxf(A[2], C[2]);
		if (fabsf(A[1] - C[0]) > 0.04f || fabsf(A[1]) > 0.06f || A[0] > -0.2f || C[1] < 0.2f || oy < 0.5f * hmin) continue;
		if (fabsf(A[2] - C[2]) > 0.03f || fabsf(A[3] - C[3]) > 0.03f) continue;   /* mirrored halves share their top and bottom: not a neighbour that happens to touch the centre (Uncharted's chapter cards under its dialog) */
		for (int x = 0; x < n; x++) if (par[x] == c) par[x] = a;
		g[a][0] = fminf(A[0], C[0]); g[a][1] = fmaxf(A[1], C[1]); g[a][2] = fminf(A[2], C[2]); g[a][3] = fmaxf(A[3], C[3]);
	}
	float anc[256]; int edge[256];   /* per group root: its anchor, and whether it's an edge group (one that crosses the centre never is) */
	for (int a = 0; a < n; a++) if (par[a] == a) { edge[a] = g[a][0] < -0.88f && g[a][1] < 0 ? -1 : g[a][1] > 0.88f && g[a][0] > 0 ? 1 : 0; anc[a] = 0; }
	for (int pass = 0, changed = 1; changed && pass < 16; pass++) {   /* a row beside an edge group: the same edge */
		changed = 0;
		for (int a = 0; a < n; a++) if (par[a] == a && !edge[a] && !(g[a][0] < 0 && g[a][1] > 0)) for (int c = 0; c < n; c++) if (par[c] == c && edge[c]) {
			const float *A = g[a], *C = g[c];
			/* neighbours: side by side (or one above the other) -- from touching, a sliver of overlap included, to a small
			 * gap -- and lined up over half the smaller one's height (width); a wide overlap (subtitles across the
			 * minimap's box) is no neighbour */
			float gx = fmaxf(A[0], C[0]) - fminf(A[1], C[1]), gy = fmaxf(A[2], C[2]) - fminf(A[3], C[3]);   /* the gap on each axis, negative where they overlap */
			float ox = -gx, oy = -gy, wmin = fminf(A[1] - A[0], C[1] - C[0]), hmin = fminf(A[3] - A[2], C[3] - C[2]);
			int beside = gx > -0.02f && gx < 0.08f && oy > 0.5f * hmin, above = gy > -0.02f && gy < 0.08f && ox > 0.5f * wmin;
			if (beside || above) { edge[a] = edge[c]; changed = 1; break; }
		}
	}
	for (int a = 0; a < n; a++) if (par[a] == a) {
		const float cx = 0.5f * (g[a][0] + g[a][1]), w = g[a][1] - g[a][0];
		anc[a] = hud_mode_cur == 3 ? 0.0f : edge[a] ? (hud_mode_cur == 1 ? 0.0f : (float)edge[a]) : (fabsf(cx) < 0.15f && w < 0.5f) ? 0.0f : cx;
	}
	{	static int log = -1; if (log < 0) { const char *e = getenv("RECOMP_HUD_LOG"); log = e ? atoi(e) : 0; }
		if (log >= 2) for (int a = 0; a < n; a++) if (par[a] == a) {   /* RECOMP_HUD_LOG=2: the groups */
			int m = 0; for (int x = 0; x < n; x++) m += par[x] == a;
			fprintf(stderr, "    hud group %d: %d draws, x %.3f..%.3f y %.3f..%.3f, edge %d, anchor %.3f\n", a, m, g[a][0], g[a][1], g[a][2], g[a][3], edge[a], anc[a]);
		}
	}
	for (int a = 0; a < n; a++) {
		BatchDraw *bd = &batch.d[idx[a]];
		SDL_GPUViewport *vp = &bd->vp; const float A = anc[par[a]];
		vp->x += 0.5f * (A + 1.0f) * vp->w * (1.0f - 1.0f / k); vp->w /= k;   /* NDC A lands where it did; everything about it 1/k as wide */
		n_hud_draws++;
		/* Senran v14: a HUD draw may be a mixed-2D candidate now; its mix_box was measured
		 * against the pre-layout viewport, so recompute it from the transformed one (hud_b is
		 * the draw's NDC extent). The layer pass divides vp by the render scale, so box and
		 * viewport stay consistent; the scissor clip in issue_draws uses this box. */
		if (bd->mix || bd->mix_box.w > 0) {   /* v93: alpha-scissor box follows the moved viewport too */
			const float px0 = vp->x + (bd->hud_b[0] + 1.0f) * 0.5f * vp->w, px1 = vp->x + (bd->hud_b[1] + 1.0f) * 0.5f * vp->w;
			const float py0 = vp->y + (1.0f - bd->hud_b[3]) * 0.5f * vp->h, py1 = vp->y + (1.0f - bd->hud_b[2]) * 0.5f * vp->h;
			bd->mix_box.x = (int)floorf(fminf(px0, px1)); bd->mix_box.y = (int)floorf(fminf(py0, py1));
			bd->mix_box.w = (int)ceilf(fmaxf(px0, px1)) - bd->mix_box.x; bd->mix_box.h = (int)ceilf(fmaxf(py0, py1)) - bd->mix_box.y;
		}
	}
}
static void batch_flush_body(const char *why);
static void batch_flush(const char *why) {
	if (batch_flushing) { static int said; if (!said++) fprintf(stderr, "    gpu: batch_flush (%s) called from inside batch_flush: ignored (a bug: report it)\n", why); return; }
	batch_flushing = 1; batch_flush_body(why); batch_flushing = 0;
	if (nview_released) view_released_free();   /* evicted view variants: nothing unsubmitted binds them now */
}

/* FRAGCOLOR copy coalescing (Senran v5): a skill/enemy frame can carry 80+ FRAGCOLOR draws, each
 * splitting the scene render pass for its copy -- on a tile GPU (Mali) every split stores and
 * reloads the colour+depth attachments. Consecutive copies merge into the first when nothing
 * between them writes colour inside the later copy's extent: the merged copy (taken before the
 * group, widened to the union of the extents) then still holds exactly the colour each merged
 * draw would have copied. A FRAGCOLOR draw's write extent is its narrowed copy extent; any other
 * draw's is its scissor (an upper bound); HUD draws (moved by hud_layout) and view passes block
 * a merge. RECOMP_FETCH_COALESCE=0 disables. */
static uint32_t n_fetch_coalesced;
static int rect_disjoint(uint32_t ax, uint32_t ay, uint32_t aw, uint32_t ah, int bx, int by, int bw, int bh) {
	return bw <= 0 || bh <= 0 || (int)(ax + aw) <= bx || bx + bw <= (int)ax || (int)(ay + ah) <= by || by + bh <= (int)ay;
}
static void fetch_coalesce(void) {
	static int on = -1; if (on < 0) { const char *e = getenv("RECOMP_FETCH_COALESCE"); on = !(e && *e == '0'); }
	if (!on || batch.nev < 2) return;
	int leader = -1;
	for (int e = 0; e < batch.nev; e++) {
		BatchEvent *ev = &batch.ev[e];
		if (!ev->fetch) { leader = -1; continue; }
		if (leader < 0) { leader = e; continue; }
		BatchEvent *ld = &batch.ev[leader];
		if (ev->src != ld->src || ev->dst != ld->dst) { leader = e; continue; }
		int ok = 1;
		for (int i = ld->pos; i < ev->pos && ok; i++) {
			BatchDraw *b = &batch.d[i];
			if (b->hud) { ok = 0; break; }
			/* this draw's colour-write extent: its own FRAGCOLOR copy extent if it has one, else its scissor */
			int wx = b->sc.x, wy = b->sc.y, ww = b->sc.w, wh = b->sc.h;
			for (int k = leader; k < e; k++) if (batch.ev[k].fetch && batch.ev[k].pos == i) {
				/* the copy extent before any union widening of the leader: a merged event's own extent */
				wx = (int)batch.ev[k].x; wy = (int)batch.ev[k].y; ww = (int)batch.ev[k].w; wh = (int)batch.ev[k].h;
				if (k == leader) { /* leader's rect may already be the union: its draw's extent is inside it, still an upper bound */ }
				break;
			}
			if (!rect_disjoint(ev->x, ev->y, ev->w, ev->h, wx, wy, ww, wh)) ok = 0;
		}
		if (!ok) { leader = e; continue; }
		uint32_t x1 = ld->x + ld->w > ev->x + ev->w ? ld->x + ld->w : ev->x + ev->w;
		uint32_t y1 = ld->y + ld->h > ev->y + ev->h ? ld->y + ld->h : ev->y + ev->h;
		if (ev->x < ld->x) ld->x = ev->x;
		if (ev->y < ld->y) ld->y = ev->y;
		ld->w = x1 - ld->x; ld->h = y1 - ld->y;
		ev->drop = 1; n_fetch_coalesced++; v88c[V88_FETCH_COAL]++;   /* v88 log-only */
	}
}
/* ---- Senran v13 mixed-resolution delta layer ("2x Pintar", mixed_on above): a contiguous group of
 * candidate draws (mix_classify, in gfx_gpu_draw) is drawn at guest resolution instead of render
 * scale. The scene colour over the group's box is downsampled (linear blit) into two 1x layers,
 * mix_seed and mix_lo; the group draws into mix_lo with its own pipelines remade without a
 * depth/stencil attachment (candidates test depth ALWAYS and write neither depth nor stencil, so
 * the attachment was dead weight) and its viewport/scissor divided by the render scale; then the
 * aux pass composites (mix_lo - mix_seed) onto the scene with ONE/ONE blending, scissored to the
 * box. Seeding with the scene itself is what makes the delta right for any src-dependent blend:
 * an alpha blend's delta is a*(src - seed), added to the scene's own texels, so the 2x detail
 * under a translucent quad survives and only the quad's contribution is 1x. The error against
 * drawing at scale is a*(scene - seed) a texel -- the scene's own high frequencies, scaled by the
 * quad's alpha. A group is bounded by the batch: an event (FRAGCOLOR copy, view) or any flush
 * (ring wrap, retire, scene end) ends it, each piece seeding and compositing on its own, which is
 * correct but pays the seed+composite per piece; the early partial flush is held while a group is
 * still open (gfx_gpu_draw). Any failure making the layers, a variant pipeline or the composite
 * pipeline leaves the group to the normal scene pass, unchanged. */
static SDL_GPUGraphicsPipeline *mix_variant(PipeEntry *p) {   /* p's pipeline without depth/stencil, cached; the entry is revalidated because pipe_evict reuses PipeEntry slots */
	static struct { PipeEntry *src; GfxBlend blend; int cull_sdl, ckind; const void *vse, *fse; SDL_GPUGraphicsPipeline *pipe; } cache[64];
	static int ncache, next;
	for (int i = 0; i < ncache; i++) if (cache[i].src == p) {
		if (cache[i].pipe && cache[i].cull_sdl == p->cull_sdl && cache[i].ckind == p->ckind && cache[i].vse == p->vse && cache[i].fse == p->fse
		    && !memcmp(&cache[i].blend, &p->blend, sizeof(GfxBlend)))
			return cache[i].pipe;
		if (cache[i].pipe) SDL_ReleaseGPUGraphicsPipeline(gpu(), cache[i].pipe);
		cache[i].pipe = 0;
		GfxDraw d; memset(&d, 0, sizeof d);
		d.blend = p->blend; d.cull = p->cull; d.depth_func = 7; d.stencil_func = 7; d.stencil_cmask = d.stencil_wmask = 0xff;
		int null_fs = 0; SDL_GPUGraphicsPipelineCreateInfo ci; SDL_GPUColorTargetDescription ctd;
		pipe_create_info(&d, (const ShaderEntry *)p->vse, (const ShaderEntry *)p->fse, 0, p->ckind, 0, 0, p->cull_sdl, &null_fs, &ci, &ctd);
		ci.target_info.color_target_descriptions = &ctd;
		cache[i].blend = p->blend; cache[i].cull_sdl = p->cull_sdl; cache[i].ckind = p->ckind; cache[i].vse = p->vse; cache[i].fse = p->fse;
		cache[i].pipe = gfx_pipeline_create(gpu(), &ci);
		if (!cache[i].pipe) fprintf(stderr, "    gpu: mixed-2D variant pipeline: %s (group drawn at scale)\n", SDL_GetError());
		return cache[i].pipe;
	}
	int i = ncache < 64 ? ncache++ : next++ % 64;
	if (cache[i].pipe) SDL_ReleaseGPUGraphicsPipeline(gpu(), cache[i].pipe);
	memset(&cache[i], 0, sizeof cache[i]); cache[i].src = p;
	return mix_variant(p);
}
static SDL_GPUTexture *mix_tex[2];   /* file-static: transisi Free Battle membersihkan seed/drawn dari sisa UI Dojo (batch_flush_body) */
static SDL_GPUTexture *mix_layer(int which) {   /* 0 seed, 1 drawn; guest size x effect_scale (v81), the scene's format, remade on a size/kind/scale change */
	SDL_GPUTexture **tex = mix_tex; static uint32_t w, h; static int kind = -1;
	const float eff = effect_scale();
	const uint32_t lw = (uint32_t)ceilf(batch.gw * eff), lh = (uint32_t)ceilf(batch.gh * eff);
	if (tex[0] && (w != lw || h != lh || kind != batch.gkind)) {
		for (int i = 0; i < 2; i++) { SDL_ReleaseGPUTexture(gpu(), tex[i]); tex[i] = 0; }
	}
	if (!tex[which]) {
		SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = kind_format(batch.gkind),
			.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, .width = lw, .height = lh,
			.layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		tex[which] = SDL_CreateGPUTexture(gpu(), &tci);
		if (!tex[which]) { static int told; if (!told++) fprintf(stderr, "    gpu: mixed-2D layer %ux%u: SDL_CreateGPUTexture failed: %s (groups drawn at scale)\n", lw, lh, SDL_GetError()); return 0; }
		w = lw; h = lh; kind = batch.gkind;
		last_mix_w = lw; last_mix_h = lh; last_mix_effect = eff;
		fprintf(stderr, "    gpu: effect-layer %ux%u (effect %.2fx of guest %ux%u)\n", lw, lh, eff, batch.gw, batch.gh);
	}
	return tex[which];
}
/* Senran v55 BISECT: the v49 per-draw CPU state cache is REMOVED (mix-layer
 * viewport/scissor dedup + uniform fast-diff + its counters), leaving UI
 * v49-v51 (with the v54 overlay diet) on the v48-behaviour kernel. v53/v54
 * entered Pantai Tropis but combat FPS halved vs v52 (median 29.1 -> 17.9,
 * v54 no better) with scene GPU unchanged, so this isolates cache vs UI:
 * if v55 FPS recovers, the cache was the cost; if not, the UI overlay/window
 * delta is. The scene-layer viewport/scissor dedup below predates v49 (it was
 * already in the safe v48) and stays; the 1x mix layer sets viewport+scissor
 * unconditionally again, and uniform dedup is the full memcmp again. */
/* vc217 reduced layers: one colour+depth set for mobs (mob_res_pct
 * of the scene texels) and one for particles (fixed 50%), so a mob
 * pct other than 50 never resizes the fx layer mid-segment. 0 seed,
 * 1 drawn, 2 depth. Allocated at the flush (half_layers_for). */
enum { HALF_SLOT_MOB = 0, HALF_SLOT_FX = 1 };
static struct { SDL_GPUTexture *tex[3]; uint32_t w, h; int kind, pct; }
	half_layer[2] = { { {0,0,0}, 0, 0, -1, 0 }, { {0,0,0}, 0, 0, -1, 0 } };
static int half_mob_pct_alloc;   /* pct the mob layer was sized for this flush */
/* vc217 half-layer issue filters: which tagged draws a pass takes.
 * Kedip 2026-12-23: no filter drops an fx draw any more. The old
 * FX_THIN/ALL_FXTHIN parity filters are kept as names only and now
 * issue whole (FX_ONLY / ALL), so no call site can reintroduce
 * sequence-parity thinning by picking the old filter. */
enum { ISSUE_ALL = 0, ISSUE_NON_HALF, ISSUE_MOB_ONLY, ISSUE_FX_ONLY,
       ISSUE_FX_THIN_ONLY, ISSUE_NON_FX, ISSUE_NON_MOB, ISSUE_ALL_FXTHIN };
static int issue_wants(int filter, const BatchDraw *b) {
	switch (filter) {
	case ISSUE_NON_HALF: return b->half == HALF_NONE;
	case ISSUE_MOB_ONLY: return b->half == HALF_MOB;
	case ISSUE_FX_ONLY: return b->half == HALF_FX;
	case ISSUE_FX_THIN_ONLY: return b->half == HALF_FX;   /* was parity-thin; now whole */
	case ISSUE_NON_FX: return b->half != HALF_FX;
	case ISSUE_NON_MOB: return b->half != HALF_MOB;
	case ISSUE_ALL_FXTHIN: return 1;   /* was parity-thin; now whole */
	default: return 1;
	}
}
/* the recorded draws [pos, end) into the open render pass rp; layer: the 1x mix layer (variant
 * pipelines, viewport/scissor divided by the render scale, scissor also clipped to box_lo);
 * layer 3 = sub3d, layer 4 = vc217 reduced layer (own pipeline, vp/sc scaled) */
static void issue_draws_filtered(SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *rp, int pos, int end, int layer, const SDL_Rect *box_lo, int filter) {
	PipeEntry *lpipe = 0; SDL_GPUGraphicsPipeline *lvar = 0; const BatchDraw *last = 0; SDL_GPUBuffer *last_fbuf = 0; int ibound = 0; SDL_GPUBuffer *ibound_buf = 0;
	SDL_GPUViewport last_vp; SDL_Rect last_sc; int have_vp = 0, have_sc = 0;   /* this pass's issued viewport/scissor (scene layer; pre-v49 dedup) */
	const int pc_on = pass_count_on();
	const int rs_on = record_stats_on();
	const int lean4 = cpu_lean() & 4;   /* v96: loop invariants hoisted out of the per-draw issue path (pass_ms skill audit; output identical) */
	const int alpha_sc = alpha_scissor_on();
	const float mix_fx = layer == 1 ? effect_scale() / scale_f(batch.gsx) : 1.0f;
	const float mix_fy = layer == 1 ? effect_scale() / scale_f(batch.gsy) : 1.0f;
	const float sub_fx = layer == 3 ? sub3d_ratio(sub3d_mode(), batch.gsx) : 1.0f;   /* v117: scene texels -> absolute-factor layer texels */
	const float sub_fy = layer == 3 ? sub3d_ratio(sub3d_mode(), batch.gsy) : 1.0f;
	/* vc217 layer 4: scene texels -> layer texels = allocated dim/scene
	 * per axis (mob pct or fx 50%), so geometry lands where the
	 * composite's full-frame uv sample expects it at every pct. */
	const int half_slot = filter == ISSUE_MOB_ONLY ? HALF_SLOT_MOB : HALF_SLOT_FX;
	const uint32_t half_sw = sub3d_scene_dim(batch.vw, batch.gsx), half_sh = sub3d_scene_dim(batch.vh, batch.gsy);
	const float half_fx = layer == 4 && half_layer[half_slot].w && half_sw ? (float)half_layer[half_slot].w / (float)half_sw : 0.5f;
	const float half_fy = layer == 4 && half_layer[half_slot].h && half_sh ? (float)half_layer[half_slot].h / (float)half_sh : 0.5f;
	for (int i = pos; i < end && !batch.debug_clear; i++) {
		BatchDraw *b = &batch.d[i];
		if (!issue_wants(filter, b)) continue;   /* vc217 half-layer routing */
		if (!b->pipe->pipe) continue;   /* (gpu_overlap: its pipeline failed to build -- dropped, the state before it still current) */
		SDL_GPUGraphicsPipeline *pipe = layer == 1 || layer == 2 ? mix_variant(b->pipe) : b->pipe->pipe;   /* layer 3 sub3d / layer 4 half: own pipeline, depth attachment included */
		if (!pipe) continue;   /* (mix_group pre-made every variant; a failure there drew the group at scale instead) */
		if (pc_on && layer != 1) { n_pipe_draws++; /* Senran v28: layer 2 = depthless scene segment */ if (lpipe && b->pipe != lpipe) n_pipe_switch++; }
		if (pipe != lvar) { SDL_BindGPUGraphicsPipeline(rp, pipe); lvar = pipe; lpipe = b->pipe; if (rs_on) rec_stats.pipe_bind++; }
		/* SDL_GPU's viewport/scissor/stencil reference are dynamic state, not baked into the pipeline:
		 * a pass that never sets a viewport rasterises nothing (a real bug here once: no errors, the
		 * target left as Metal's magenta fill); a stencil reference never set stays 0 */
		if (!last || last->stencil_ref != b->stencil_ref) { SDL_SetGPUStencilReference(rp, b->stencil_ref); if (rs_on) rec_stats.stencil_set++; }
		if (layer == 4) {
			/* vc217 reduced layer: viewport/scissor scaled into the
			 * mob-pct / fx-50% layer; projection (incl. Hor+ widening)
			 * untouched, so the composite is a plain full-frame upscale. */
			SDL_GPUViewport vp = b->vp;
			vp.x *= half_fx; vp.w *= half_fx; vp.y *= half_fy; vp.h *= half_fy;
			if (!issue_state_memo_on() || !have_vp || memcmp(&last_vp, &vp, sizeof vp)) { SDL_SetGPUViewport(rp, &vp); last_vp = vp; have_vp = 1; if (rs_on) rec_stats.vp_set++; } else n_state_memo_saved++;
			SDL_Rect sc = { (int)floorf(b->sc.x * half_fx), (int)floorf(b->sc.y * half_fy), 0, 0 };
			sc.w = (int)ceilf((b->sc.x + b->sc.w) * half_fx) - sc.x;
			sc.h = (int)ceilf((b->sc.y + b->sc.h) * half_fy) - sc.y;
			if (sc.w < 0) sc.w = 0;
			if (sc.h < 0) sc.h = 0;
			if (!issue_state_memo_on() || !have_sc || memcmp(&last_sc, &sc, sizeof sc)) { SDL_SetGPUScissor(rp, &sc); last_sc = sc; have_sc = 1; if (rs_on) rec_stats.sc_set++; } else n_state_memo_saved++;
		} else if (layer == 3) {
			/* v116 sub3d: viewport/scissor scaled into the layer; the
			 * projection (incl. Hor+ widening) is untouched, so the
			 * composite is a plain full-frame upscale. No alpha-scissor
			 * box here: it is in scene texels, and the layer already
			 * cuts the fragment rate. */
			SDL_GPUViewport vp = b->vp;
			vp.x *= sub_fx; vp.w *= sub_fx; vp.y *= sub_fy; vp.h *= sub_fy;
			if (!issue_state_memo_on() || !have_vp || memcmp(&last_vp, &vp, sizeof vp)) { SDL_SetGPUViewport(rp, &vp); last_vp = vp; have_vp = 1; if (rs_on) rec_stats.vp_set++; } else n_state_memo_saved++;
			SDL_Rect sc = { sub3d_scissor_lo_gs(b->sc.x, sub3d_mode(), batch.gsx), sub3d_scissor_lo_gs(b->sc.y, sub3d_mode(), batch.gsy), 0, 0 };
			sc.w = sub3d_scissor_hi_gs(b->sc.x + b->sc.w, sub3d_mode(), batch.gsx) - sc.x;
			sc.h = sub3d_scissor_hi_gs(b->sc.y + b->sc.h, sub3d_mode(), batch.gsy) - sc.y;
			if (sc.w < 0) sc.w = 0;
			if (sc.h < 0) sc.h = 0;
			if (!issue_state_memo_on() || !have_sc || memcmp(&last_sc, &sc, sizeof sc)) { SDL_SetGPUScissor(rp, &sc); last_sc = sc; have_sc = 1; if (rs_on) rec_stats.sc_set++; } else n_state_memo_saved++;
		} else if (layer == 1) {
			/* v81: scene texels -> layer texels = effect_scale / scene scale
			 * (1/scene at effect 1x, exactly the old Pintar mapping). */
			const float fx = mix_fx, fy = mix_fy;   /* v96: hoisted above */
			SDL_GPUViewport vp = b->vp;
			vp.x *= fx; vp.w *= fx; vp.y *= fy; vp.h *= fy;
			/* state memo: exact-equal vp/sc within this pass is not re-set
			 * (dynamic state persists in a pass; the scene layer already
			 * deduped this way). RECOMP_ISSUE_STATE_MEMO=0 = unconditional. */
			if (!issue_state_memo_on() || !have_vp || memcmp(&last_vp, &vp, sizeof vp)) { SDL_SetGPUViewport(rp, &vp); last_vp = vp; have_vp = 1; if (rs_on) rec_stats.vp_set++; } else n_state_memo_saved++;
			/* guest scissor: endpoints mapped to the layer, rounded outward so the layer covers the scene scissor */
			SDL_Rect sc = { (int)floorf(b->sc.x * fx), (int)floorf(b->sc.y * fy), 0, 0 };
			sc.w = (int)ceilf((b->sc.x + b->sc.w) * fx) - sc.x;
			sc.h = (int)ceilf((b->sc.y + b->sc.h) * fy) - sc.y;
			if (box_lo) {
				if (sc.x < box_lo->x) { sc.w -= box_lo->x - sc.x; sc.x = box_lo->x; }
				if (sc.y < box_lo->y) { sc.h -= box_lo->y - sc.y; sc.y = box_lo->y; }
				if (sc.x + sc.w > box_lo->x + box_lo->w) sc.w = box_lo->x + box_lo->w - sc.x;
				if (sc.y + sc.h > box_lo->y + box_lo->h) sc.h = box_lo->y + box_lo->h - sc.y;
				if (sc.w < 0) sc.w = 0;
				if (sc.h < 0) sc.h = 0;
			}
			if (!issue_state_memo_on() || !have_sc || memcmp(&last_sc, &sc, sizeof sc)) { SDL_SetGPUScissor(rp, &sc); last_sc = sc; have_sc = 1; if (rs_on) rec_stats.sc_set++; } else n_state_memo_saved++;
		} else {
			if (!have_vp || memcmp(&last_vp, &b->vp, sizeof b->vp)) { SDL_SetGPUViewport(rp, &b->vp); last_vp = b->vp; have_vp = 1; if (rs_on) rec_stats.vp_set++; }
			/* Senran v17 choice 1+6: exact quad bbox scissor, deduped state set. */
			SDL_Rect sc = b->sc;
			if (alpha_sc && b->mix_box.w > 0 && b->mix_box.h > 0) {   /* v93: HUD/2D draws too (box exact for count<=16, guest scissor otherwise; hud_layout recomputes it when narrowed) -- UI/text overdraw was never scissored */
				int x0 = sc.x > b->mix_box.x ? sc.x : b->mix_box.x;
				int y0 = sc.y > b->mix_box.y ? sc.y : b->mix_box.y;
				int x1 = sc.x + sc.w < b->mix_box.x + b->mix_box.w ? sc.x + sc.w : b->mix_box.x + b->mix_box.w;
				int y1 = sc.y + sc.h < b->mix_box.y + b->mix_box.h ? sc.y + sc.h : b->mix_box.y + b->mix_box.h;
				if (x1 > x0 && y1 > y0) { if (b->hud) { od_stats.hud_scissor++; od_stats.hud_scissor_saved += (double)sc.w * sc.h - (double)(x1 - x0) * (y1 - y0); } sc = (SDL_Rect){ x0, y0, x1 - x0, y1 - y0 }; }
			}
			if (!have_sc || memcmp(&last_sc, &sc, sizeof sc)) { SDL_SetGPUScissor(rp, &sc); last_sc = sc; have_sc = 1; if (rs_on) rec_stats.sc_set++; }
		}
		if (!last || last->wring != b->wring || last->nsbuf != b->nsbuf || last->vbuf != b->vbuf) {
			SDL_GPUBuffer *vb = b->vbuf ? b->vbuf : vring;
			if (lean4 && last && last->vbuf == b->vbuf && last->nsbuf == b->nsbuf && b->nsbuf == 2) {
				SDL_GPUBuffer *sb1 = b->wring ? wring : vb;
				SDL_BindGPUVertexStorageBuffers(rp, 1, &sb1, 1); if (rs_on) rec_stats.storage_bind++;
			} else {
			SDL_GPUBuffer *sbufs[2] = { vb, b->wring ? wring : vb };
			SDL_BindGPUVertexStorageBuffers(rp, 0, sbufs, (uint32_t)b->nsbuf); if (rs_on) rec_stats.storage_bind++;
			}
		}
		int vu_diff, fu_diff, fsamp_same = 1, vsamp_same = 1;   /* v84: reused by merge evidence below (was: full vu/fu+sampler memcmp again per draw) */
		{ (void)lean4; /* v106 split SA/tail shadow push (uniform_push) */
		  vu_diff = uniform_push(cmd, 0, 0, &b->vu, last ? &last->vu : 0);
		  if (rs_on) { if (vu_diff) rec_stats.vu_push++; else rec_stats.vu_same++; }
		  fu_diff = uniform_push(cmd, 1, 0, &b->fu, last ? &last->fu : 0);
		  if (rs_on) { if (fu_diff) rec_stats.fu_push++; else rec_stats.fu_same++; } }
		if (b->ntsb) { int fd = -1; fsamp_same = 0;
			if (last) { int m = last->ntsb < b->ntsb ? last->ntsb : b->ntsb; for (int k2 = 0; k2 < m; k2++) if (memcmp(&last->tsb[k2], &b->tsb[k2], sizeof b->tsb[0])) { fd = k2; break; } if (fd < 0 && last->ntsb != b->ntsb) fd = m; }
			if (!last || fd >= 0) { int from = lean4 && last && fd > 0 ? fd : 0; if (from < b->ntsb) SDL_BindGPUFragmentSamplers(rp, (uint32_t)from, b->tsb + from, (uint32_t)(b->ntsb - from)); if (rs_on) rec_stats.fsamp_bind++; } else { fsamp_same = 1; if (rs_on) rec_stats.fsamp_same++; } }
		if (b->nvtsb) { int fd = -1; vsamp_same = 0;
			if (last) { int m = last->nvtsb < b->nvtsb ? last->nvtsb : b->nvtsb; for (int k2 = 0; k2 < m; k2++) if (memcmp(&last->vtsb[k2], &b->vtsb[k2], sizeof b->vtsb[0])) { fd = k2; break; } if (fd < 0 && last->nvtsb != b->nvtsb) fd = m; }
			if (!last || fd >= 0) { int from = lean4 && last && fd > 0 ? fd : 0; if (from < b->nvtsb) SDL_BindGPUVertexSamplers(rp, (uint32_t)from, b->vtsb + from, (uint32_t)(b->nvtsb - from)); if (rs_on) rec_stats.vsamp_bind++; } else { vsamp_same = 1; if (rs_on) rec_stats.vsamp_same++; } }
		SDL_GPUBuffer *fbuf = b->qslot >= 0 ? qbuf : b->fwring ? (wring ? wring : vring) : 0;
		if (fbuf && fbuf != last_fbuf) { SDL_BindGPUFragmentStorageBuffers(rp, 0, &fbuf, 1); last_fbuf = fbuf; if (rs_on) rec_stats.storage_bind++; }
		if (b->indexed) {
			{ SDL_GPUBuffer *want_ib = b->ibuf ? b->ibuf : iring; if (ibound != b->isize || ibound_buf != want_ib) { SDL_GPUBufferBinding ib = { .buffer = want_ib }; SDL_BindGPUIndexBuffer(rp, &ib, b->isize == 2 ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT); ibound = b->isize; ibound_buf = want_ib; if (rs_on) rec_stats.index_bind++; } }   /* ring or v99 persistent buffer; rebound on buffer/element-size change */
			SDL_DrawGPUIndexedPrimitives(rp, b->nidx, 1, b->iring_off / (uint32_t)b->isize, (int32_t)b->first_vertex, 0);   /* gl_VertexIndex = index + first_vertex: this draw's records in the ring (the GPU-side fetch: the game's own index, first_vertex 0) */
		} else SDL_DrawGPUPrimitives(rp, b->nidx, 1, b->first_vertex, 0);   /* gl_VertexIndex = first_vertex + i */
		if (rs_on) { /* v83 merge evidence (v96: only with RECORD_STATS on -- it ran per draw in production for a log counter; output identical, merge counter stays 0 when stats off): same pipe/viewport/scissor/stencil/storage/uniforms/samplers/indexing as previous issued draw */
		  static const BatchDraw *mp; static int mrun;
		  int cand = last && layer == 0 && b->pipe == last->pipe && b->stencil_ref == last->stencil_ref
		    && !memcmp(&b->vp, &last->vp, sizeof b->vp) && !memcmp(&b->sc, &last->sc, sizeof b->sc)
		    && b->wring == last->wring && b->fwring == last->fwring && b->nsbuf == last->nsbuf
		    && b->ntsb == last->ntsb && b->nvtsb == last->nvtsb && b->indexed == last->indexed && b->isize == last->isize
		    && b->qslot < 0 && last->qslot < 0 && !b->hud && !last->hud && !b->mix && !last->mix
		    && !vu_diff && !fu_diff && fsamp_same && vsamp_same;   /* v84: bind compares above already proved these equal */
		  merge_draw_total++;
		  if (cand) { merge_cand_total++; if (rs_on) { rec_stats.merge_cand++; if (mp != last) rec_stats.merge_runs++; } mrun++; }
		  else mrun = 0;
		  mp = b; (void)mrun; }
		if (rs_on) { rec_stats.issued++; rec_stats.draw_calls++;
		  if (layer != 1) { const ShaderEntry *vse = b->pipe->vse, *fse = b->pipe->fse;
		    const int slim = uniform_slim_on();
		    desc_census_note(&desc_census, desc_layout_key(vse ? vse->nsmp : 0, b->nsbuf,
		      slim ? (vse && vse->motion ? 4 : 2) : (vse && vse->motion ? 2 : 1),
		      b->pipe->fp_disabled ? 0 : (fse ? fse->nsmp : 0), (b->fwring || b->qslot >= 0) ? 1 : 0,
		      slim ? (fse && fse->motion ? 4 : 2) : (fse && fse->motion ? 2 : 1),
		      b->pipe->fetch, b->pipe->fp_disabled)); } }
		last = b;
	}
}
static void issue_draws(SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *rp, int pos, int end, int layer, const SDL_Rect *box_lo) {
	/* Kedip 2026-12-23: normal routing issues every draw whole at
	 * scene scale, tagged fx included, whenever the half layer did
	 * not take their segment/batch (scene gate, Render 3D engaged,
	 * kill-switch, partial flush). Visual-exact; the old parity
	 * thinning here was the residual Reduced flicker. */
	issue_draws_filtered(cmd, rp, pos, end, layer, box_lo, ISSUE_ALL);
}
/* the scene's draws [pos, end) in one render pass (the flush's normal run) */
static uint64_t n_depthless_seg, n_depthless_draws;   /* Senran v28 */

/* Census rame (2026-12-23): aggregate every normal scene segment into
 * rame_acc when RECOMP_RAME_CENSUS=1.  Counter-only: reads recorded
 * BatchDraw/PipeEntry state, changes nothing.  Half-layer and sub3d
 * runs issue outside scene_pass_run, so their engage/fallback is read
 * from half_stats/kedip-diag in the same 60-present window instead. */
static RameCensus rame_acc;
static void rame_census_scan(int pos, int end) {
	if (!rame_census_on() || end <= pos || !batch.color) return;
	static RameDrawInfo *buf; static int cap;
	const int n = end - pos;
	if (n > cap) { RameDrawInfo *nb = realloc(buf, sizeof *nb * (size_t)n); if (!nb) return; buf = nb; cap = n; }
	const double guest_px = batch.gw && batch.gh ? (double)batch.gw * (double)batch.gh : 0;
	for (int i = 0; i < n; i++) {
		const BatchDraw *b = &batch.d[pos + i];
		const PipeEntry *pp = b->pipe;
		const ShaderEntry *fse = pp ? (const ShaderEntry *)pp->fse : 0;
		RameDrawInfo *d = &buf[i];
		memset(d, 0, sizeof *d);
		d->query = b->qslot >= 0;
		d->fetch = pp && pp->fetch;
		d->frag_blend = fse && fse->fzero;
		d->routed = b->half != HALF_NONE || b->mix || b->sub3d == SUB3D_3D;
		d->fp_disabled = pp && pp->fp_disabled;
		if (pp) {
			d->blend_present = pp->blend.present;
			d->blend_mask = pp->blend.mask;
			d->color_func = pp->blend.color_func;
			d->alpha_func = pp->blend.alpha_func;
			d->kill = pp->killf;
			d->nsmp = pp->nsmp;
			d->depth_write = pp->depth_write;
			d->depth_always = pp->depth_func == 7;
		}
		d->hud = b->hud;
		d->half = b->half == HALF_MOB ? 1 : b->half == HALF_FX ? 2 : 0;
		d->indices = b->nidx;
		if (guest_px > 0 && b->sc.w > 0 && b->sc.h > 0)
			d->scissor_screens = (double)b->sc.w * (double)b->sc.h / guest_px;
	}
	RameSegmentInfo seg;
	seg.present = batch.presented;
	seg.debug_clear = batch.debug_clear;
	seg.attach_px = (uint64_t)scaled_dim(batch.gw, batch.gsx) * (uint64_t)scaled_dim(batch.gh, batch.gsy);
	rame_census_segment(&rame_acc, &seg, buf, n);
}
static void scene_pass_run(SDL_GPUCommandBuffer *cmd, int pos, int end, int *first, const char **pc_inside) {
	rame_census_scan(pos, end);
	v88c[V88_SCENE_SEG]++;   /* v88 log-only: one scene render-pass segment issuing draws */
	/* Senran v28: a segment whose draws all test depth ALWAYS, write no depth and
	 * run no stencil op (title/menu/effect layers: 52 of 55 draws) does not need
	 * the depth attachment at all. Omitting it (depthless pipeline variants, as
	 * mix_variant makes) leaves the depth texture untouched -- NOT the v17
	 * DONT_CARE diet reverted in v21: nothing is discarded, the attachment is
	 * simply absent where provably unused, so no tile load/store for it.
	 * RECOMP_DEPTHLESS_SEG=0 disables. */
	{ static int dl = -1; if (dl < 0) { const char *e = getenv("RECOMP_DEPTHLESS_SEG"); dl = !(e && *e == '0'); }
	  if (dl && batch.depth && !batch.debug_clear && end > pos) {
		int ok = 1;
		for (int i = pos; i < end && ok; i++) { PipeEntry *pp = batch.d[i].pipe;
			if (!pp || !pp->pipe || pp->depth_func != 7 || pp->depth_write || pp->fp_disabled
			    || pp->stencil_func != 7 || pp->stencil_fail || pp->depth_fail || pp->depth_pass
			    || pp->two_sided_stencil || (cpu_lean() & 1 ? pp->depthf : usse_program_uses_depthf(usse_get(pp->fprog))) || !mix_variant(pp)) ok = 0; }
		if (ok) {
			if (*first && batch.clear_ds) {   /* the scene's depth clear still happens, once */
				SDL_GPUColorTargetInfo cti = { .texture = batch.color, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
				SDL_GPUDepthStencilTargetInfo dti = { .texture = batch.depth, .clear_depth = batch.clear_z, .clear_stencil = batch.clear_s,
					.load_op = SDL_GPU_LOADOP_CLEAR, .stencil_load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE, .stencil_store_op = SDL_GPU_STOREOP_STORE };
				SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, &dti);
				if (pass_count_on()) pc_scene_pass(&pass_count, 0);
				n_batch_pass++; SDL_EndGPURenderPass(rp);
			}
			SDL_GPUColorTargetInfo cti = { .texture = batch.color, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
			SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, 0);
			if (pass_count_on()) pc_scene_pass(&pass_count, *first ? 0 : *pc_inside);
			*pc_inside = 0; n_batch_pass++; *first = 0;
			n_depthless_seg++; n_depthless_draws += (uint64_t)(end - pos);
			issue_draws(cmd, rp, pos, end, 2, 0);
			SDL_EndGPURenderPass(rp);
			return;
		}
	  } }
	SDL_GPUColorTargetInfo cti = { .texture = batch.color, .load_op = batch.debug_clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD, .clear_color = (SDL_FColor){0, 1, 0, 1}, .store_op = SDL_GPU_STOREOP_STORE };
	/* depth/stencil: cleared to the surface's background values by the scene's first pass
	 * unless force-loaded, loaded otherwise; always stored -- later passes and later scenes
	 * sharing the surface load it (force_store's guest-memory round trip isn't done: the
	 * combined format's download layout is backend-defined) */
	int clear = *first && batch.clear_ds;
	/* Senran v21: v17 stencil load/store diet reverted. DONT_CARE in a segment with no
	 * stencil draw destroys stencil a later segment/scene loads (and skips the clear),
	 * which cut opaque menu/terrain/character rectangles on device v20 -- the first
	 * build where the diet ever reached gameplay. */
	SDL_GPUDepthStencilTargetInfo dti = { .texture = batch.depth, .clear_depth = batch.clear_z, .clear_stencil = batch.clear_s,
		.load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
		.stencil_load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
		.store_op = SDL_GPU_STOREOP_STORE,
		.stencil_store_op = SDL_GPU_STOREOP_STORE };
	SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, batch.depth ? &dti : 0);
	if (pass_count_on()) pc_scene_pass(&pass_count, *first ? 0 : *pc_inside);
	*pc_inside = 0;
	n_batch_pass++; *first = 0;
	issue_draws(cmd, rp, pos, end, 0, 0);
	SDL_EndGPURenderPass(rp);
}

/* Senran v29: v28's depthless segment was all-or-nothing -- title's 3 opaque draws
 * poisoned the whole 55-draw segment (device counter: 0.005 seg/frame, scene ms
 * identical to v27). Split the segment into depthless/normal runs in draw order,
 * but only when profitable: at most 3 runs (each extra pass costs a colour tile
 * store/load) and the depthless runs hold at least half the draws and >=8 draws. */
static int draw_depthless_ok(int i) {
	PipeEntry *pp = batch.d[i].pipe;
	return pp && pp->pipe && pp->depth_func == 7 && !pp->depth_write && !pp->fp_disabled
	    && pp->stencil_func == 7 && !pp->stencil_fail && !pp->depth_fail && !pp->depth_pass
	    && !pp->two_sided_stencil && !(cpu_lean() & 1 ? pp->depthf : usse_program_uses_depthf(usse_get(pp->fprog))) && mix_variant(pp);
}
static void scene_pass(SDL_GPUCommandBuffer *cmd, int pos, int end, int *first, const char **pc_inside) {
	static int dl = -1; if (dl < 0) { const char *e = getenv("RECOMP_DEPTHLESS_SEG"); dl = !(e && *e == '0'); }
	if (dl && batch.depth && !batch.debug_clear && end - pos >= 8) {
		int runs = 1, dl_draws = 0, prev = draw_depthless_ok(pos);
		for (int i = pos; i < end; i++) { int ok = draw_depthless_ok(i); dl_draws += ok; if (i > pos && ok != prev) runs++; prev = ok; }
		if (runs > 1 && runs <= 3 && dl_draws >= 8 && dl_draws * 2 >= end - pos) {
			int i = pos;
			while (i < end) { int ok = draw_depthless_ok(i), j = i + 1;
				while (j < end && draw_depthless_ok(j) == ok) j++;
				scene_pass_run(cmd, i, j, first, pc_inside); i = j; }
			return;
		}
	}
	scene_pass_run(cmd, pos, end, first, pc_inside);
}
/* one mix group [pos, end): seed, draw at 1x, composite the delta. 0: not done, the caller draws
 * the group in the scene pass instead (nothing was written). */
static int mix_group(SDL_GPUCommandBuffer *cmd, int pos, int end, int *first, const char **pc_inside) {
	if (!batch.gw || !batch.gh || batch.debug_clear) return 0;
	const int sx = batch.gsx, sy = batch.gsy, sw = (int)scaled_dim(batch.gw, sx), sh = (int)scaled_dim(batch.gh, sy);   /* sx/sy quarter units */
	SDL_Rect box = batch.d[pos].mix_box;
	for (int i = pos + 1; i < end; i++) {
		const SDL_Rect *r = &batch.d[i].mix_box;
		if (r->x < box.x) { box.w += box.x - r->x; box.x = r->x; }
		if (r->y < box.y) { box.h += box.y - r->y; box.y = r->y; }
		if (r->x + r->w > box.x + box.w) box.w = r->x + r->w - box.x;
		if (r->y + r->h > box.y + box.h) box.h = r->y + r->h - box.y;
	}
	/* aligned to the guest grid and grown a guest pixel each side: the composite's bilinear tap at
	 * the box edge reads a seeded texel, and the delta there is zero (both layers seeded alike).
	 * Through guest coordinates, so a fractional scale (1.5x: guest rows of 1 and 2 texels) aligns
	 * the same way an integer one does. */
	{
		const int margin = effect_scale() < 0.999f ? 2 : 1;   /* v81: wider seeded edge at sub-1x layer */
		int gx0 = (int)floorf(box.x / scale_f(sx)) - margin, gy0 = (int)floorf(box.y / scale_f(sy)) - margin;
		int gx1 = (int)ceilf((box.x + box.w) / scale_f(sx)) + margin, gy1 = (int)ceilf((box.y + box.h) / scale_f(sy)) + margin;
		if (gx0 < 0) gx0 = 0; if (gy0 < 0) gy0 = 0;
		if (gx1 > (int)batch.gw) gx1 = (int)batch.gw; if (gy1 > (int)batch.gh) gy1 = (int)batch.gh;
		box.x = scaled_coord(gx0, sx); box.y = scaled_coord(gy0, sy);
		box.w = scaled_coord(gx1, sx) - box.x; box.h = scaled_coord(gy1, sy) - box.y;
	}
	if (box.w <= 0 || box.h <= 0) return 0;
	{	/* Senran v14 profitability: saving = sum(area) x (sx*sy - 1) fullscreen fragment
		 * equivalents; cost = the composite over the box at scale + two seed blits reading
		 * it at scale, ~box_area x (1 + 2/(sx*sy)). Sparse glyphs in a wide box lose: draw
		 * those at scale instead of paying seed+composite for nothing. */
		double sum = 0; for (int i = pos; i < end; i++) sum += batch.d[i].mix_area;
		const double box_area = (double)box.w * box.h / ((double)sw * sh);
		const double area_scale = sx * sy * 0.0625;   /* texels a guest pixel, quarter units: 4 at 2x, 2.25 at 1.5x, 0.25 at 0.5x (Pintar's saving shrinks with it, so groups pass less often there) */
		double saving, cost;
		if (effect_scale() >= 0.999f) {   /* Pintar 1x layer: the proven v14 formula, unchanged */
			saving = sum * (area_scale - 1); cost = box_area * (1.0 + 2.0 / area_scale);
		} else {
			/* v81 sub-1x layer (e.g. 0.5x under a 1x scene): candidate
			 * fragments drop from area_scale to eff^2 texels a guest
			 * pixel; seed+composite still touch the box at scene rate
			 * plus layer-rate reads. Conservative: sparse groups stay
			 * in the scene pass (rej_group counter) instead of paying
			 * seed+composite for nothing. */
			const double eff2 = (double)effect_scale() * effect_scale();
			saving = sum * (area_scale - eff2);
			cost = box_area * (area_scale + 2.0 * eff2);
		}
		/* v97: sub-1x layer (Lowest) hanya jalan bila untungnya jelas: log perangkat lemah composite
		 * nonzero cuma ~4/285 dtk, seed+composite di GPU lemah gampang rugi. */
		{ const double ratio = box_area > 0 ? sum / box_area : 0; if (ratio > od_stats.max_sum_box) od_stats.max_sum_box = ratio; } /* v156: log proves how far groups are from the sum/box>=4 gate at 1x+0.5x */
		if (saving < (effect_scale() < 0.999f ? 2.0 : 1.2) * cost) { od_stats.rej_group++; return 0; }
	}
	SDL_GPUTexture *seed = mix_layer(0), *lo = mix_layer(1);
	if (!seed || !lo || !aux_pipeline(kind_format(batch.gkind), 1)) return 0;
	for (int i = pos; i < end; i++) if (batch.d[i].pipe->pipe && !mix_variant(batch.d[i].pipe)) return 0;
	if (*first && batch.clear_ds && batch.depth) {   /* the scene's depth clear still happens before any later depth-tested draw */
		SDL_GPUColorTargetInfo cti = { .texture = batch.color, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPUDepthStencilTargetInfo dti = { .texture = batch.depth, .clear_depth = batch.clear_z, .clear_stencil = batch.clear_s,
			.load_op = SDL_GPU_LOADOP_CLEAR, .stencil_load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE, .stencil_store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, &dti);
		if (pass_count_on()) pc_scene_pass(&pass_count, 0);
		*pc_inside = 0;
		n_batch_pass++;
		SDL_EndGPURenderPass(rp);
	}
	*first = 0;
	const uint32_t lw = (uint32_t)ceilf(batch.gw * effect_scale()), lh = (uint32_t)ceilf(batch.gh * effect_scale());
	SDL_Rect box_lo = { (int)floorf((float)box.x / (float)sw * (float)lw), (int)floorf((float)box.y / (float)sh * (float)lh), 0, 0 };
	box_lo.w = (int)ceilf((float)(box.x + box.w) / (float)sw * (float)lw) - box_lo.x;
	box_lo.h = (int)ceilf((float)(box.y + box.h) / (float)sh * (float)lh) - box_lo.y;
	if (box_lo.x < 0) { box_lo.w += box_lo.x; box_lo.x = 0; }
	if (box_lo.y < 0) { box_lo.h += box_lo.y; box_lo.y = 0; }
	if (box_lo.x + box_lo.w > (int)lw) box_lo.w = (int)lw - box_lo.x;
	if (box_lo.y + box_lo.h > (int)lh) box_lo.h = (int)lh - box_lo.y;
	if (box_lo.w <= 0 || box_lo.h <= 0) return 0;   /* v81: the layer box the scene box maps to (guest box at effect 1x) */
	for (int i = 0; i < 2; i++) {   /* seed both layers from the scene as it stands before the group */
		SDL_GPUBlitInfo bl = { .source = { .texture = batch.color, .x = (Uint32)box.x, .y = (Uint32)box.y, .w = (Uint32)box.w, .h = (Uint32)box.h },
			.destination = { .texture = i ? lo : seed, .x = (Uint32)box_lo.x, .y = (Uint32)box_lo.y, .w = (Uint32)box_lo.w, .h = (Uint32)box_lo.h },
			.load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_LINEAR };
		SDL_BlitGPUTexture(cmd, &bl);
	}
	{
		SDL_GPUColorTargetInfo cti = { .texture = lo, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, 0);
		if (pass_count_on()) pc_other_pass(&pass_count);
		n_batch_pass++;
		issue_draws(cmd, rp, pos, end, 1, &box_lo);
		SDL_EndGPURenderPass(rp);
	}
	AuxU u = { { 1, 0, 0, 0 }, { 1.0f / (float)sw, 1.0f / (float)sh, 0, 0 } };
	if (!aux_pass(cmd, batch.color, (uint32_t)sw, (uint32_t)sh, lo, seed, dummy_texture(), &u, &box, SDL_GPU_LOADOP_LOAD, 1, kind_format(batch.gkind)))
		return 0;   /* (the pipeline was pre-made above: this cannot fail after the seed blits in practice) */
	n_batch_pass++;
	od_stats.groups++; od_stats.composites++; od_stats.moved_draws += (uint32_t)(end - pos);
	od_stats.composite_area += (double)box.w * box.h / ((double)sw * sh);
	return 1;
}
/* ---- Senran v116 sub-1x 3D layer (sub3d.h): a contiguous run of
 * depth-dependent draws of the presented 960x544 scene at render scale
 * 1x is drawn into a 0.75x/0.5x colour+depth layer seeded from the
 * scene, delta-composited back (mix_group's aux pass), and its depth
 * is written back into the scene depth. UI/HUD/text draws (depth
 * ALWAYS) stay in the 1x scene between runs, so text, present/post,
 * touch and Hor+ geometry are v115's. The batch decision (sub3d_decide,
 * in batch_flush_body) is all-or-nothing: any blocker, a split scene, a
 * movie frame or a light scene leaves the whole batch on the normal
 * scene pass. Layers/pipelines are made in the decision, before
 * anything is issued, so a group here cannot fail half-way. */
static SDL_GPUTexture *sub_tex[3];   /* 0 seed, 1 drawn, 2 depth */
static uint32_t sub_w, sub_h; static int sub_kind = -1, sub_mode_tex;
static int sub3d_layers(int mode) {
	const uint32_t lw = sub3d_dim(batch.vw, mode), lh = sub3d_dim(batch.vh, mode);   /* v117: visible, not stride */
	if (sub_tex[0] && (sub_w != lw || sub_h != lh || sub_kind != batch.gkind || sub_mode_tex != mode)) {
		for (int i = 0; i < 3; i++) { SDL_ReleaseGPUTexture(gpu(), sub_tex[i]); sub_tex[i] = 0; }
	}
	for (int i = 0; i < 3; i++) if (!sub_tex[i]) {
		SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D,
			.format = i == 2 ? depth_format() : kind_format(batch.gkind),
			.usage = i == 2 ? SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER
			                : SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
			.width = lw, .height = lh, .layer_count_or_depth = 1, .num_levels = 1,
			.sample_count = SDL_GPU_SAMPLECOUNT_1 };
		sub_tex[i] = SDL_CreateGPUTexture(gpu(), &tci);
		if (!sub_tex[i]) { fprintf(stderr, "    gpu: sub3d layer %ux%u: %s (batch at 1x)\n", lw, lh, SDL_GetError()); return 0; }
	}
	if (sub_w != lw || sub_h != lh || sub_mode_tex != mode)
		fprintf(stderr, "    gpu: sub3d layer %ux%u (3D %.2fx of visible %ux%u stride %ux%u scene %.2fx, UI at scene scale)\n",
		        lw, lh, (double)sub3d_factor(mode), batch.vw, batch.vh, batch.gw, batch.gh,
		        (double)scale_f(batch.gsx));
	sub_w = lw; sub_h = lh; sub_kind = batch.gkind; sub_mode_tex = mode;
	return 1;
}
static SDL_GPUGraphicsPipeline *sub3d_depth_pipe(void) {
	static SDL_GPUGraphicsPipeline *pipe; static int tried;
	if (pipe || tried) return pipe;
	tried = 1;
	static const char *msl =
		"#include <metal_stdlib>\nusing namespace metal;\n"
		"struct VOut { float4 position [[position]]; };\n"
		"vertex VOut main0(uint vid [[vertex_id]]) { float2 p[3] = { float2(-1,1), float2(3,1), float2(-1,-3) }; VOut o; o.position = float4(p[vid], 0, 1); return o; }\n"
		"struct DOut { float d [[depth(any)]]; };\n"
		"fragment DOut main0_sub3d_depth(VOut in [[stage_in]], texture2d<float> z [[texture(0)]], sampler s [[sampler(0)]], constant float2 &f [[buffer(0)]]) { DOut o; o.d = z.read(uint2(in.position.xy * f)).r; return o; }\n";
	SDL_GPUShader *vs = builtin_shader(msl, "main0", vk_fullscreen_vert, sizeof vk_fullscreen_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
	SDL_GPUShader *fs = builtin_shader(msl, "main0_sub3d_depth", vk_sub3d_depth_frag, sizeof vk_sub3d_depth_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
	if (!vs || !fs) { fprintf(stderr, "    gpu: sub3d depth shader: %s (batch at 1x)\n", SDL_GetError()); return 0; }
	SDL_GPUGraphicsPipelineCreateInfo ci = {0};
	ci.vertex_shader = vs; ci.fragment_shader = fs;
	ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	ci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
	ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
	SDL_GPUDepthStencilState dss = {0};
	dss.enable_depth_test = true; dss.enable_depth_write = true; dss.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
	ci.depth_stencil_state = dss;
	ci.target_info.num_color_targets = 0; ci.target_info.has_depth_stencil_target = true;
	ci.target_info.depth_stencil_format = depth_format();
	pipe = gfx_pipeline_create(gpu(), &ci);
	if (!pipe) fprintf(stderr, "    gpu: sub3d depth pipeline: %s (batch at 1x)\n", SDL_GetError());
	return pipe;
}
/* the whole-batch decision, before anything is issued: SUB3D_OK only
 * when every gate in sub3d.h passes and the layers/pipelines exist */
static int sub3d_decide(const char *why) {
	if (sub3d_mode() == SUB3D_OFF) return SUB3D_R_OFF;   /* vc217: no batch scan when Render 3D is off (the common Full case); stats were only recorded when mode != OFF anyway */
	Sub3dBatch b; memset(&b, 0, sizeof b);
	b.mode = sub3d_mode(); b.presented = batch.presented; b.movie = batch.movie;
	b.gw = batch.gw; b.gh = batch.gh; b.vw = batch.vw; b.vh = batch.vh; b.gsx = batch.gsx; b.gsy = batch.gsy;
	b.has_depth = batch.depth != 0; b.depth_cleared = batch.clear_ds;
	{ static int horplus_ok = -1; if (horplus_ok < 0) { const char *e = getenv("RECOMP_SUB3D_HORPLUS"); horplus_ok = e && *e == '1'; }
	  b.widen = horplus_ok ? 1.0f : window_aspect_widen(); }   /* vc204 V-clipping guard (sub3d.h) */
	b.whole_scene = why && !strcmp(why, "end of scene");
	b.debug_clear = batch.debug_clear; b.draws = batch.n;
	int prev3d = 0;
	uint64_t blk[SUB3D_B_N] = {0};
	for (int i = 0; i < batch.n; i++) {
		BatchDraw *d = &batch.d[i];
		int cls = d->qslot >= 0 ? SUB3D_BLOCK : d->sub3d;
		if (cls == SUB3D_BLOCK) { b.blockers++; blk[d->qslot >= 0 ? SUB3D_B_QSLOT : (d->sub3d_why < SUB3D_B_N ? d->sub3d_why : SUB3D_B_NONE)]++; }
		else if (cls == SUB3D_3D) {
			b.draws_3d++; if (d->pipe && d->pipe->depth_write) b.draws_depth_write++;
			if (!prev3d) b.runs_3d++;
		}
		prev3d = cls == SUB3D_3D;
	}
	for (int e = 0; e < batch.nev; e++)   /* a view of the scene depth would read the cleared surface */
		if (batch.ev[e].view && batch.ev[e].from_depth && batch.ev[e].src == batch.depth) { b.blockers++; blk[SUB3D_B_VIEW]++; }
	int r = sub3d_batch_ok(&b);
	if (r == SUB3D_OK && (!sub3d_layers(b.mode) || !aux_pipeline(kind_format(batch.gkind), 1) || !sub3d_depth_pipe()))
		r = SUB3D_R_BLOCK;
	if (b.mode != SUB3D_OFF && b.presented) {
		sub3d_stats.fallback[r]++; sub3d_stats.seen++;
		if (r == SUB3D_OK) sub3d_stats.ok++;
		sub3d_stats.cand3d += (uint64_t)b.draws_3d;
		for (int i = 0; i < SUB3D_B_N; i++) sub3d_stats.blk[i] += blk[i];
		sub3d_stats.last_vw = b.vw; sub3d_stats.last_vh = b.vh;
		sub3d_stats.last_gw = b.gw; sub3d_stats.last_gh = b.gh;
		sub3d_stats.last_gsx = b.gsx; sub3d_stats.last_gsy = b.gsy;
		sub3d_stats.last_draws = b.draws; sub3d_stats.last_3d = b.draws_3d;
		sub3d_stats.last_runs = b.runs_3d; sub3d_stats.last_blk = b.blockers;
		sub3d_stats.last_reason = r; sub3d_stats.last_movie = b.movie;
	}
	return r;
}
static void sub3d_group(SDL_GPUCommandBuffer *cmd, int pos, int end, int *first, const char **pc_inside, int *depth_started) {
	const int mode = sub3d_mode();
	const uint32_t sw = sub3d_scene_dim(batch.vw, batch.gsx), sh = sub3d_scene_dim(batch.vh, batch.gsy);   /* v117 visible scene texels (stride padding untouched) */
	if (*first && batch.clear_ds && batch.depth) {   /* the scene depth clear, once (mix_group's rule) */
		SDL_GPUColorTargetInfo cti = { .texture = batch.color, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPUDepthStencilTargetInfo dti = { .texture = batch.depth, .clear_depth = batch.clear_z, .clear_stencil = batch.clear_s,
			.load_op = SDL_GPU_LOADOP_CLEAR, .stencil_load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE, .stencil_store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, &dti);
		if (pass_count_on()) pc_scene_pass(&pass_count, 0);
		*pc_inside = 0; n_batch_pass++; SDL_EndGPURenderPass(rp);
	}
	*first = 0;
	{   /* seed the drawn layer from the scene as it stands, copy it to the seed layer */
		SDL_GPUBlitInfo bl = { .source = { .texture = batch.color, .w = sw, .h = sh },
			.destination = { .texture = sub_tex[1], .w = sub_w, .h = sub_h },
			.load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_LINEAR };
		SDL_BlitGPUTexture(cmd, &bl);
		SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
		SDL_GPUTextureLocation src = { .texture = sub_tex[1] }, dst = { .texture = sub_tex[0] };
		SDL_CopyGPUTextureToTexture(cp, &src, &dst, sub_w, sub_h, 1, false);
		SDL_EndGPUCopyPass(cp);
	}
	{
		SDL_GPUColorTargetInfo cti = { .texture = sub_tex[1], .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPUDepthStencilTargetInfo dti = { .texture = sub_tex[2], .clear_depth = batch.clear_z, .clear_stencil = batch.clear_s,
			.load_op = *depth_started ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR,
			.stencil_load_op = *depth_started ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR,
			.store_op = SDL_GPU_STOREOP_STORE, .stencil_store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, &dti);
		if (pass_count_on()) pc_other_pass(&pass_count);
		n_batch_pass++;
		issue_draws(cmd, rp, pos, end, 3, 0);
		SDL_EndGPURenderPass(rp);
		*depth_started = 1;
	}
	{   /* delta composite over the whole frame: untouched scene texels
	     * (UI drawn before the run) stay exact, as in mix_group */
		AuxU u = { { 1, 0, 0, 0 }, { 1.0f / (float)sw, 1.0f / (float)sh, 0, 0 } };
		aux_pass(cmd, batch.color, sw, sh, sub_tex[1], sub_tex[0], dummy_texture(), &u, 0,
		         SDL_GPU_LOADOP_LOAD, 1, kind_format(batch.gkind));
		n_batch_pass++;
	}
	{   /* depth back into the scene depth (nearest layer texel) */
		SDL_GPUDepthStencilTargetInfo dti = { .texture = batch.depth,
			.load_op = SDL_GPU_LOADOP_LOAD, .stencil_load_op = SDL_GPU_LOADOP_LOAD,
			.store_op = SDL_GPU_STOREOP_STORE, .stencil_store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, 0, 0, &dti);
		if (pass_count_on()) pc_other_pass(&pass_count);
		n_batch_pass++;
		SDL_BindGPUGraphicsPipeline(rp, sub3d_depth_pipe());
		SDL_GPUViewport vp = { 0, 0, (float)sw, (float)sh, 0.0f, 1.0f };
		SDL_SetGPUViewport(rp, &vp);
		SDL_Rect sc = { 0, 0, (int)sw, (int)sh };
		SDL_SetGPUScissor(rp, &sc);
		SDL_GPUTextureSamplerBinding tb = { sub_tex[2], nearest_sampler() };
		SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
		float f[2] = { sub3d_ratio(mode, batch.gsx), sub3d_ratio(mode, batch.gsy) };   /* scene texel -> layer texel */
		SDL_PushGPUFragmentUniformData(cmd, 0, f, sizeof f);
		SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
		SDL_EndGPURenderPass(rp);
	}
	sub3d_stats.groups++; sub3d_stats.draws += (uint64_t)(end - pos);
	{ static int said_active; if (!said_active) { said_active = 1;
		fprintf(stderr, "    gpu: sub3d ACTIVE first group: %d 3D draws into %ux%u layer, visible %ux%u stride %ux%u scene %.2fx, UI at scene scale\n",
		        end - pos, sub_w, sub_h, batch.vw, batch.vh, batch.gw, batch.gh, (double)scale_f(batch.gsx)); } }
}
/* ---- Senran vc217 candidate: mob-pct / particle-0.5x layers
 * (half_layer.h). Tagged draws (HALF_MOB: EN00 body + matched outline;
 * HALF_FX: transparent effect draws under Effects=Reduced) are
 * deferred inside one opaque segment, rendered into a colour+depth
 * layer at mob_res_pct% / half the scene texels, then delta-
 * composited. Mob
 * composite carries its depth and strict-tests/writes scene depth
 * (occlusion vs wall/main/boss/playable exact, outline kept);
 * particle layer depth is a conservative 2x2 downsample of scene
 * depth. Segment/batch gates fall back to the original draw order
 * (fx: issued whole at scene scale), never a half-applied frame. Disabled while
 * Render 3D (sub3d) engaged: that already lowers the whole 3D scene. */
/* size one slot's layer for pct% of the scene texels (mob slider /
 * fx 50); reallocates only when dims/kind change, so dragging the
 * slider reallocates once per step, not per frame. */
static int half_layers_for(int slot, int pct) {
	const uint32_t sw = sub3d_scene_dim(batch.vw, batch.gsx), sh = sub3d_scene_dim(batch.vh, batch.gsy);
	const uint32_t lw = half_dim_pct(sw, pct), lh = half_dim_pct(sh, pct);
	if (half_layer[slot].tex[0] && (half_layer[slot].w != lw || half_layer[slot].h != lh || half_layer[slot].kind != batch.gkind)) {
		for (int i = 0; i < 3; i++) { SDL_ReleaseGPUTexture(gpu(), half_layer[slot].tex[i]); half_layer[slot].tex[i] = 0; }
	}
	for (int i = 0; i < 3; i++) if (!half_layer[slot].tex[i]) {
		SDL_GPUTextureCreateInfo tci = { .type = SDL_GPU_TEXTURETYPE_2D,
			.format = i == 2 ? depth_format() : kind_format(batch.gkind),
			.usage = i == 2 ? SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER
			                : SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
			.width = lw, .height = lh, .layer_count_or_depth = 1, .num_levels = 1,
			.sample_count = SDL_GPU_SAMPLECOUNT_1 };
		half_layer[slot].tex[i] = SDL_CreateGPUTexture(gpu(), &tci);
		if (!half_layer[slot].tex[i]) { fprintf(stderr, "    gpu: %s layer %ux%u (%d%%): %s (segment at scene scale)\n", slot == HALF_SLOT_MOB ? "mob" : "fx", lw, lh, pct, SDL_GetError()); return 0; }
	}
	if (half_layer[slot].w != lw || half_layer[slot].h != lh || half_layer[slot].pct != pct)
		fprintf(stderr, "    gpu: %s layer %ux%u (%d%% of scene %ux%u, visible %ux%u scene %.2fx)\n",
		        slot == HALF_SLOT_MOB ? "mob" : "fx", lw, lh, pct, sw, sh, batch.vw, batch.vh, (double)scale_f(batch.gsx));
	half_layer[slot].w = lw; half_layer[slot].h = lh; half_layer[slot].kind = batch.gkind; half_layer[slot].pct = pct;
	return 1;
}
static SDL_GPUGraphicsPipeline *mob_half_pipe(SDL_GPUTextureFormat fmt, int dir) {
	static struct { SDL_GPUTextureFormat fmt; int dir; SDL_GPUGraphicsPipeline *pipe; } cache[8];
	static int ncache;
	for (int i = 0; i < ncache; i++) if (cache[i].fmt == fmt && cache[i].dir == dir) return cache[i].pipe;
	if (ncache == 8) return 0;
	static const char *msl =
		"#include <metal_stdlib>\nusing namespace metal;\n"
		"struct VOut { float4 position [[position]]; };\n"
		"vertex VOut main0(uint vid [[vertex_id]]) { float2 p[3] = { float2(-1,1), float2(3,1), float2(-1,-3) }; VOut o; o.position = float4(p[vid], 0, 1); return o; }\n"
		"struct MOut { float4 c [[color(0)]]; float d [[depth(any)]]; };\n"
		"fragment MOut main0_mob_half(VOut in [[stage_in]], texture2d<float> t0 [[texture(0)]], texture2d<float> t1 [[texture(1)]], texture2d<float> t2 [[texture(2)]], sampler s0 [[sampler(0)]], sampler s1 [[sampler(1)]], sampler s2 [[sampler(2)]], constant float4 &q [[buffer(0)]]) { float2 uv = in.position.xy * q.xy; float z = t2.sample(s2, uv).r; if (z == q.z) discard_fragment(); MOut o; o.c = t0.sample(s0, uv) - t1.sample(s1, uv); o.d = z; return o; }\n";
	SDL_GPUShader *vs = builtin_shader(msl, "main0", vk_fullscreen_vert, sizeof vk_fullscreen_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
	SDL_GPUShader *fs = builtin_shader(msl, "main0_mob_half", vk_mob_half_composite_frag, sizeof vk_mob_half_composite_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 1);
	if (!vs || !fs) { fprintf(stderr, "    gpu: mob half composite shader: %s (segment at scene scale)\n", SDL_GetError()); return 0; }
	SDL_GPUGraphicsPipelineCreateInfo ci = {0};
	ci.vertex_shader = vs; ci.fragment_shader = fs;
	ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	ci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
	ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
	SDL_GPUColorTargetDescription ctd = { .format = fmt };
	ctd.blend_state.enable_blend = true;
	ctd.blend_state.src_color_blendfactor = ctd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
	ctd.blend_state.src_alpha_blendfactor = ctd.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
	ctd.blend_state.color_blend_op = ctd.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
	ci.target_info.num_color_targets = 1; ci.target_info.color_target_descriptions = &ctd;
	ci.target_info.has_depth_stencil_target = true;
	ci.target_info.depth_stencil_format = depth_format();
	SDL_GPUDepthStencilState dss = {0};
	dss.enable_depth_test = true; dss.enable_depth_write = true;
	dss.compare_op = dir < 0 ? SDL_GPU_COMPAREOP_LESS : SDL_GPU_COMPAREOP_GREATER;   /* strict: coplanar main/boss keeps colour */
	ci.depth_stencil_state = dss;
	SDL_GPUGraphicsPipeline *pipe = gfx_pipeline_create(gpu(), &ci);
	if (!pipe) fprintf(stderr, "    gpu: mob half composite pipeline: %s (segment at scene scale)\n", SDL_GetError());
	cache[ncache].fmt = fmt; cache[ncache].dir = dir; cache[ncache].pipe = pipe; ncache++;
	return pipe;
}
static SDL_GPUGraphicsPipeline *fx_half_depth_pipe(void) {
	static SDL_GPUGraphicsPipeline *pipe; static int tried;
	if (pipe || tried) return pipe;
	tried = 1;
	static const char *msl =
		"#include <metal_stdlib>\nusing namespace metal;\n"
		"struct VOut { float4 position [[position]]; };\n"
		"vertex VOut main0(uint vid [[vertex_id]]) { float2 p[3] = { float2(-1,1), float2(3,1), float2(-1,-3) }; VOut o; o.position = float4(p[vid], 0, 1); return o; }\n"
		"struct DOut { float d [[depth(any)]]; };\n"
		"fragment DOut main0_fx_half_depth(VOut in [[stage_in]], texture2d<float> z [[texture(0)]], sampler s [[sampler(0)]], constant float4 &q [[buffer(0)]]) { uint2 p = uint2(in.position.xy) * 2u; uint2 hi = uint2(q.xy) - 1u; float a = z.read(min(p, hi)).r; float b = z.read(min(p + uint2(1,0), hi)).r; float c = z.read(min(p + uint2(0,1), hi)).r; float d = z.read(min(p + uint2(1,1), hi)).r; DOut o; o.d = q.z < 0.0f ? min(min(a,b),min(c,d)) : max(max(a,b),max(c,d)); return o; }\n";
	SDL_GPUShader *vs = builtin_shader(msl, "main0", vk_fullscreen_vert, sizeof vk_fullscreen_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
	SDL_GPUShader *fs = builtin_shader(msl, "main0_fx_half_depth", vk_fx_half_depth_frag, sizeof vk_fx_half_depth_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
	if (!vs || !fs) { fprintf(stderr, "    gpu: fx half depth shader: %s (segment issued whole at scene scale)\n", SDL_GetError()); return 0; }
	SDL_GPUGraphicsPipelineCreateInfo ci = {0};
	ci.vertex_shader = vs; ci.fragment_shader = fs;
	ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	ci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
	ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
	SDL_GPUDepthStencilState dss = {0};
	dss.enable_depth_test = true; dss.enable_depth_write = true; dss.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
	ci.depth_stencil_state = dss;
	ci.target_info.num_color_targets = 0; ci.target_info.has_depth_stencil_target = true;
	ci.target_info.depth_stencil_format = depth_format();
	pipe = gfx_pipeline_create(gpu(), &ci);
	if (!pipe) fprintf(stderr, "    gpu: fx half depth pipeline: %s (segment issued whole at scene scale)\n", SDL_GetError());
	return pipe;
}
static void half_first_clear(SDL_GPUCommandBuffer *cmd, int *first, const char **pc_inside) {
	if (*first && batch.clear_ds && batch.depth) {
		SDL_GPUColorTargetInfo cti = { .texture = batch.color, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPUDepthStencilTargetInfo dti = { .texture = batch.depth, .clear_depth = batch.clear_z, .clear_stencil = batch.clear_s,
			.load_op = SDL_GPU_LOADOP_CLEAR, .stencil_load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE, .stencil_store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, &dti);
		if (pass_count_on()) pc_scene_pass(&pass_count, 0);
		*pc_inside = 0; n_batch_pass++; SDL_EndGPURenderPass(rp);
	}
	*first = 0;
}
static void half_seed(SDL_GPUCommandBuffer *cmd, int slot, uint32_t sw, uint32_t sh) {
	SDL_GPUBlitInfo bl = { .source = { .texture = batch.color, .w = sw, .h = sh },
		.destination = { .texture = half_layer[slot].tex[1], .w = half_layer[slot].w, .h = half_layer[slot].h },
		.load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_LINEAR };
	SDL_BlitGPUTexture(cmd, &bl);
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTextureLocation src = { .texture = half_layer[slot].tex[1] }, dst = { .texture = half_layer[slot].tex[0] };
	SDL_CopyGPUTextureToTexture(cp, &src, &dst, half_layer[slot].w, half_layer[slot].h, 1, false);
	SDL_EndGPUCopyPass(cp);
}
static void half_scene_issue(SDL_GPUCommandBuffer *cmd, int pos, int end, int filter, int *first, const char **pc_inside) {
	int any = 0;
	for (int i = pos; i < end; i++) if (issue_wants(filter, &batch.d[i]) && batch.d[i].pipe->pipe) { any = 1; break; }
	if (!any) return;
	SDL_GPUColorTargetInfo cti = { .texture = batch.color, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
	int clear = *first && batch.clear_ds;
	SDL_GPUDepthStencilTargetInfo dti = { .texture = batch.depth, .clear_depth = batch.clear_z, .clear_stencil = batch.clear_s,
		.load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
		.stencil_load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
		.store_op = SDL_GPU_STOREOP_STORE, .stencil_store_op = SDL_GPU_STOREOP_STORE };
	SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, batch.depth ? &dti : 0);
	if (pass_count_on()) pc_scene_pass(&pass_count, *first ? 0 : *pc_inside);
	*pc_inside = 0; n_batch_pass++; *first = 0;
	issue_draws_filtered(cmd, rp, pos, end, 0, 0, filter);
	SDL_EndGPURenderPass(rp);
}
static void mob_half_group(SDL_GPUCommandBuffer *cmd, int pos, int end, int dir, int count, int *first, const char **pc_inside) {
	const uint32_t sw = sub3d_scene_dim(batch.vw, batch.gsx), sh = sub3d_scene_dim(batch.vh, batch.gsy);
	half_first_clear(cmd, first, pc_inside);
	half_seed(cmd, HALF_SLOT_MOB, sw, sh);
	{
		SDL_GPUColorTargetInfo cti = { .texture = half_layer[HALF_SLOT_MOB].tex[1], .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPUDepthStencilTargetInfo dti = { .texture = half_layer[HALF_SLOT_MOB].tex[2], .clear_depth = batch.clear_z, .clear_stencil = batch.clear_s,
			.load_op = SDL_GPU_LOADOP_CLEAR, .stencil_load_op = SDL_GPU_LOADOP_CLEAR,
			.store_op = SDL_GPU_STOREOP_STORE, .stencil_store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, &dti);
		if (pass_count_on()) pc_other_pass(&pass_count);
		n_batch_pass++;
		issue_draws_filtered(cmd, rp, pos, end, 4, 0, ISSUE_MOB_ONLY);
		SDL_EndGPURenderPass(rp);
	}
	{
		SDL_GPUColorTargetInfo cti = { .texture = batch.color, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPUDepthStencilTargetInfo dti = { .texture = batch.depth,
			.load_op = SDL_GPU_LOADOP_LOAD, .stencil_load_op = SDL_GPU_LOADOP_LOAD,
			.store_op = SDL_GPU_STOREOP_STORE, .stencil_store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, &dti);
		if (pass_count_on()) pc_other_pass(&pass_count);
		n_batch_pass++;
		SDL_BindGPUGraphicsPipeline(rp, mob_half_pipe(kind_format(batch.gkind), dir));
		SDL_GPUViewport vp = { 0, 0, (float)sw, (float)sh, 0.0f, 1.0f };
		SDL_SetGPUViewport(rp, &vp);
		SDL_Rect sc = { 0, 0, (int)sw, (int)sh };
		SDL_SetGPUScissor(rp, &sc);
		static SDL_GPUSampler *linear;
		if (!linear) { SDL_GPUSamplerCreateInfo ci = {0}; ci.min_filter = ci.mag_filter = SDL_GPU_FILTER_LINEAR; ci.address_mode_u = ci.address_mode_v = ci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE; linear = SDL_CreateGPUSampler(gpu(), &ci); }
		SDL_GPUTextureSamplerBinding tb[3] = { { half_layer[HALF_SLOT_MOB].tex[1], linear }, { half_layer[HALF_SLOT_MOB].tex[0], linear }, { half_layer[HALF_SLOT_MOB].tex[2], nearest_sampler() } };
		SDL_BindGPUFragmentSamplers(rp, 0, tb, 3);
		float q[4] = { 1.0f / (float)sw, 1.0f / (float)sh, batch.clear_z, (float)dir };
		SDL_PushGPUFragmentUniformData(cmd, 0, q, sizeof q);
		SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
		SDL_EndGPURenderPass(rp);
	}
	half_stats.mob_groups++; half_stats.mob_draws += (uint64_t)count;
	{ static int said_pct; if (said_pct != half_mob_pct_alloc) { said_pct = half_mob_pct_alloc;
		fprintf(stderr, "    gpu: mob layer ACTIVE first group at %d%%: %d EN00 body+outline draws into %ux%u layer (%d%% of scene %ux%u), outline kept, main/boss/playable full\n",
		        half_mob_pct_alloc, count, half_layer[HALF_SLOT_MOB].w, half_layer[HALF_SLOT_MOB].h, half_mob_pct_alloc, sw, sh); } }
}
static void fx_half_group(SDL_GPUCommandBuffer *cmd, int pos, int end, int dir, int count, int *first, const char **pc_inside) {
	const uint32_t sw = sub3d_scene_dim(batch.vw, batch.gsx), sh = sub3d_scene_dim(batch.vh, batch.gsy);
	half_first_clear(cmd, first, pc_inside);
	half_seed(cmd, HALF_SLOT_FX, sw, sh);
	{   /* conservative scene-depth downsample into the layer depth */
		SDL_GPUDepthStencilTargetInfo dti = { .texture = half_layer[HALF_SLOT_FX].tex[2], .clear_depth = batch.clear_z, .clear_stencil = batch.clear_s,
			.load_op = SDL_GPU_LOADOP_CLEAR, .stencil_load_op = SDL_GPU_LOADOP_CLEAR,
			.store_op = SDL_GPU_STOREOP_STORE, .stencil_store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, 0, 0, &dti);
		if (pass_count_on()) pc_other_pass(&pass_count);
		n_batch_pass++;
		SDL_BindGPUGraphicsPipeline(rp, fx_half_depth_pipe());
		SDL_GPUViewport vp = { 0, 0, (float)half_layer[HALF_SLOT_FX].w, (float)half_layer[HALF_SLOT_FX].h, 0.0f, 1.0f };
		SDL_SetGPUViewport(rp, &vp);
		SDL_Rect sc = { 0, 0, (int)half_layer[HALF_SLOT_FX].w, (int)half_layer[HALF_SLOT_FX].h };
		SDL_SetGPUScissor(rp, &sc);
		SDL_GPUTextureSamplerBinding tb = { batch.depth, nearest_sampler() };
		SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
		float q[4] = { (float)sw, (float)sh, (float)dir, 0.0f };
		SDL_PushGPUFragmentUniformData(cmd, 0, q, sizeof q);
		SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
		SDL_EndGPURenderPass(rp);
	}
	{
		SDL_GPUColorTargetInfo cti = { .texture = half_layer[HALF_SLOT_FX].tex[1], .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPUDepthStencilTargetInfo dti = { .texture = half_layer[HALF_SLOT_FX].tex[2],
			.load_op = SDL_GPU_LOADOP_LOAD, .stencil_load_op = SDL_GPU_LOADOP_LOAD,
			.store_op = SDL_GPU_STOREOP_STORE, .stencil_store_op = SDL_GPU_STOREOP_STORE };
		SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &cti, 1, &dti);
		if (pass_count_on()) pc_other_pass(&pass_count);
		n_batch_pass++;
		issue_draws_filtered(cmd, rp, pos, end, 4, 0, ISSUE_FX_ONLY);
		SDL_EndGPURenderPass(rp);
	}
	{   /* delta composite over the whole frame (mix_group's aux pass) */
		AuxU u = { { 1, 0, 0, 0 }, { 1.0f / (float)sw, 1.0f / (float)sh, 0, 0 } };
		aux_pass(cmd, batch.color, sw, sh, half_layer[HALF_SLOT_FX].tex[1], half_layer[HALF_SLOT_FX].tex[0], dummy_texture(), &u, 0,
		         SDL_GPU_LOADOP_LOAD, 1, kind_format(batch.gkind));
		n_batch_pass++;
	}
	half_stats.fx_groups++; half_stats.fx_draws += (uint64_t)count;
	{ static int said; if (!said) { said = 1;
		fprintf(stderr, "    gpu: fx half ACTIVE first group: %d particle/effect draws into %ux%u layer (0.5x scene %ux%u), all draws kept, main/boss/playable full\n",
		        count, half_layer[HALF_SLOT_FX].w, half_layer[HALF_SLOT_FX].h, sw, sh); } }
}
static int half_decide(const char *why, int sub3d_ok) {
	static int kill = -1;
	if (kill < 0) { const char *e = getenv("RECOMP_HALF_LAYER"); kill = e && *e && *e == '0'; }
	const int want = !kill && (mob_res_on() || effects_mode() == FX_REDUCED);
	if (want && batch.presented) {   /* census every 60 presented frames */
		static uint64_t last_frame, l_mob_g, l_mob_d, l_fx_g, l_fx_d, l_thin, l_body, l_out, l_match, l_merged, l_coll, l_untag, l_whole;
		static uint64_t l_mob_fb[HALF_R_N], l_fx_fb[HALF_R_N];
		if (gpu_frame_no - last_frame >= 60) {
			double fr = (double)(gpu_frame_no - last_frame);
			fprintf(stderr, "    gpu: half census vc217: mob%d%% groups %.2f/fr draws %.1f/fr (body %.1f/fr outline-seen %.1f/fr matched %.1f/fr merged %.1f/fr coll %.1f/fr) fx0.5 groups %.2f/fr draws %.1f/fr thinned-fallback %.1f/fr fx-blocked-untagged %.1f/fr fx-whole-fallback %.1f/fr; mob fallback light %.2f block %.2f dir %.2f clear %.2f cap %.2f scene %.2f (blockbits %#llx), fx fallback light %.2f block %.2f dir %.2f cap %.2f scene %.2f (blockbits %#llx), last mob %d fx %d reason %s\n",
			        mob_res_pct(), (half_stats.mob_groups - l_mob_g) / fr, (half_stats.mob_draws - l_mob_d) / fr,
			        (mob_body_draws - l_body) / fr, (mob_outline_seen - l_out) / fr,
			        (mob_matched - l_match) / fr, (mob_merged - l_merged) / fr, (mob_coll - l_coll) / fr,
			        (half_stats.fx_groups - l_fx_g) / fr, (half_stats.fx_draws - l_fx_d) / fr,
			        (half_stats.fx_thinned - l_thin) / fr,
			        (half_stats.fx_blocked_untagged - l_untag) / fr,
		        (half_stats.fx_whole_fallback - l_whole) / fr,
			        (half_stats.mob_fallback[HALF_R_LIGHT] - l_mob_fb[HALF_R_LIGHT]) / fr,
			        (half_stats.mob_fallback[HALF_R_BLOCK] - l_mob_fb[HALF_R_BLOCK]) / fr,
			        (half_stats.mob_fallback[HALF_R_DIR] - l_mob_fb[HALF_R_DIR]) / fr,
			        (half_stats.mob_fallback[HALF_R_CLEAR] - l_mob_fb[HALF_R_CLEAR]) / fr,
			        (half_stats.mob_fallback[HALF_R_CAP] - l_mob_fb[HALF_R_CAP]) / fr,
			        (half_stats.mob_fallback[HALF_R_SCENE] - l_mob_fb[HALF_R_SCENE]) / fr,
			        (unsigned long long)half_stats.mob_block_bits,
			        (half_stats.fx_fallback[HALF_R_LIGHT] - l_fx_fb[HALF_R_LIGHT]) / fr,
			        (half_stats.fx_fallback[HALF_R_BLOCK] - l_fx_fb[HALF_R_BLOCK]) / fr,
			        (half_stats.fx_fallback[HALF_R_DIR] - l_fx_fb[HALF_R_DIR]) / fr,
			        (half_stats.fx_fallback[HALF_R_CAP] - l_fx_fb[HALF_R_CAP]) / fr,
			        (half_stats.fx_fallback[HALF_R_SCENE] - l_fx_fb[HALF_R_SCENE]) / fr,
			        (unsigned long long)half_stats.fx_block_bits,
			        half_stats.last_mob_count, half_stats.last_fx_count,
			        half_reason_name[half_stats.last_reason < HALF_R_N ? half_stats.last_reason : 0]);
			fprintf(stderr, "    gpu: half census gate: mob floor %d at %d%%, largest mob segment %d, largest fx segment %d (floor 16); blockbits are this window only (0x80 blend, 0x100 depth, 0x1 stencil, 0x2 fetch, 0x8 hud, 0x20 binds)\n",
			        half_mob_floor(mob_res_pct()), mob_res_pct(),
			        half_stats.max_mob_count, half_stats.max_fx_count);
			half_stats.mob_block_bits = half_stats.fx_block_bits = 0;
			half_stats.max_mob_count = half_stats.max_fx_count = 0;
			last_frame = gpu_frame_no;
			l_mob_g = half_stats.mob_groups; l_mob_d = half_stats.mob_draws; l_untag = half_stats.fx_blocked_untagged; l_whole = half_stats.fx_whole_fallback;
			l_fx_g = half_stats.fx_groups; l_fx_d = half_stats.fx_draws; l_thin = half_stats.fx_thinned;
			l_body = mob_body_draws; l_out = mob_outline_seen; l_match = mob_matched; l_merged = mob_merged; l_coll = mob_coll;
			memcpy(l_mob_fb, half_stats.mob_fallback, sizeof l_mob_fb);
			memcpy(l_fx_fb, half_stats.fx_fallback, sizeof l_fx_fb);
			mob_sample_left[0] = 6; mob_sample_left[1] = 6; mob_sample_left[2] = 2;
		}
	}
	int tagged = 0, mob_tagged = 0, fx_tagged = 0;
	half_mob_pct_alloc = 0;
	for (int i = 0; i < batch.n; i++) {
		tagged += batch.d[i].half != HALF_NONE;
		if (batch.d[i].half == HALF_MOB) { mob_tagged++; if (!half_mob_pct_alloc) half_mob_pct_alloc = batch.d[i].mob_pct; }
		if (batch.d[i].half == HALF_FX) fx_tagged++;
	}
	if (!half_mob_pct_alloc) half_mob_pct_alloc = mob_res_pct();
	if (!tagged) return 0;
	/* Kedip 2026-12-23: every batch the layer cannot take issues
	 * its fx draws whole at scene scale (issue_draws ISSUE_ALL);
	 * count them by reason instead of parity-thinning them. */
	if (!want || sub3d_ok) {   /* Render 3D already lowers the scene / kill-switch / mode switched mid-batch */
		if (half_fx_whole_fallback(HALF_R_OFF, fx_tagged)) {
			half_stats.fx_whole_fallback += (uint64_t)fx_tagged;
			half_stats.fx_whole_by_reason[HALF_R_OFF] += (uint64_t)fx_tagged;
		}
		return 0;
	}
	if (!batch.presented || batch.movie || batch.debug_clear || !batch.depth
	    || batch.vw != 960 || batch.vh != 544
	    || batch.gsx < 4 || batch.gsx > 8 || batch.gsy < 4 || batch.gsy > 8
	    || !why || strcmp(why, "end of scene")) {
		half_stats.mob_fallback[HALF_R_SCENE]++; half_stats.fx_fallback[HALF_R_SCENE]++;
		half_stats.last_reason = HALF_R_SCENE;
		if (half_fx_whole_fallback(HALF_R_SCENE, fx_tagged)) {
			half_stats.fx_whole_fallback += (uint64_t)fx_tagged;
			half_stats.fx_whole_by_reason[HALF_R_SCENE] += (uint64_t)fx_tagged;
		}
		return 0;
	}
	/* allocate only the slots this batch uses: at mob 100% no mob
	 * layer exists at all (never a full-size one), fx-only batches
	 * skip the mob pipes and vice versa. A segment whose recorded
	 * pct differs from half_mob_pct_alloc (slider moved mid-batch)
	 * falls back to scene scale in half_segment_process. */
	if ((mob_tagged && (!half_layers_for(HALF_SLOT_MOB, half_mob_pct_alloc)
	                    || !mob_half_pipe(kind_format(batch.gkind), -1)
	                    || !mob_half_pipe(kind_format(batch.gkind), 1)))
	    || (fx_tagged && (!half_layers_for(HALF_SLOT_FX, 50)
	                      || !aux_pipeline(kind_format(batch.gkind), 1)
	                      || !fx_half_depth_pipe()))) {
		half_stats.mob_fallback[HALF_R_SCENE]++; half_stats.fx_fallback[HALF_R_SCENE]++;
		half_stats.last_reason = HALF_R_SCENE;
		if (half_fx_whole_fallback(HALF_R_SCENE, fx_tagged)) {
			half_stats.fx_whole_fallback += (uint64_t)fx_tagged;
			half_stats.fx_whole_by_reason[HALF_R_SCENE] += (uint64_t)fx_tagged;
		}
		return 0;
	}
	return 1;
}
static int half_segment_end(int pos, int end) {
	for (int i = pos; i < end; i++) {
		BatchDraw *b = &batch.d[i];
		if (b->half != HALF_NONE) continue;
		PipeEntry *pp = b->pipe;
		int blended = pp && pp->blend.present && (pp->blend.color_func || pp->blend.alpha_func);
		int points = pp && pp->vse && ((const ShaderEntry *)pp->vse)->points;
		if (half_is_barrier(pp ? pp->depth_write : 0, pp ? pp->depth_func : 7,
		                    blended, b->hud, b->mix, b->qslot,
		                    pp ? pp->fetch : 0, points))
			return i;
	}
	return end;
}
/* 1 = segment held tagged draws and was issued here (half or
 * fallback order); 0 = no tagged draws, caller uses the normal runs */
static int half_segment_process(SDL_GPUCommandBuffer *cmd, int pos, int end,
                                int *first, const char **pc_inside,
                                int *mob_used, int *fx_used) {
	int mob_count = 0, fx_count = 0, mob_block = 0, fx_block = 0;
	int mob_dir = 0, fx_dir = 0, stencil_block = 0, mob_pct_mixed = 0;
	for (int i = pos; i < end; i++) {
		BatchDraw *b = &batch.d[i];
		PipeEntry *pp = b->pipe;
		if (b->half == HALF_MOB) {
			mob_count++; mob_block |= b->half_block;
			if (b->mob_pct != half_mob_pct_alloc) mob_pct_mixed = 1;   /* slider moved mid-batch: this segment stays scene scale */
			int dir = pp ? half_depth_dir(pp->depth_func) : 0;
			if (!mob_dir) mob_dir = dir; else if (dir != mob_dir) mob_dir = 0;
		} else if (b->half == HALF_FX) {
			fx_count++; fx_block |= b->half_block;
			int dir = pp ? half_depth_dir(pp->depth_func) : 0;
			if (!fx_dir) fx_dir = dir; else if (dir != fx_dir) fx_dir = 0;
		} else if (pp && (pp->stencil_func != 7 || pp->stencil_fail || pp->depth_fail || pp->depth_pass
		           || (pp->two_sided_stencil && (pp->back_stencil_func != 7 || pp->back_stencil_fail || pp->back_depth_fail || pp->back_depth_pass))))
			stencil_block = 1;   /* a stencil mask in the segment: composite cannot honour it */
	}
	if (!mob_count && !fx_count) return 0;
	int mob_reason = mob_count ? half_mob_segment_ok(mob_count, mob_block, mob_dir, batch.clear_z, *mob_used, half_mob_pct_alloc) : HALF_R_OK;
	int fx_reason = fx_count ? half_fx_segment_ok(fx_count, fx_block, fx_dir, *fx_used) : HALF_R_OK;
	if (mob_pct_mixed && mob_reason == HALF_R_OK) mob_reason = HALF_R_BLOCK;
	if (stencil_block) {
		if (mob_count && mob_reason == HALF_R_OK) mob_reason = HALF_R_BLOCK;
		if (fx_count && fx_reason == HALF_R_OK) fx_reason = HALF_R_BLOCK;
	}
	const int mob_ok = mob_count && mob_reason == HALF_R_OK;
	const int fx_ok = fx_count && fx_reason == HALF_R_OK;
	half_stats.last_mob_count = mob_count; half_stats.last_fx_count = fx_count;
	if (mob_count > half_stats.max_mob_count) half_stats.max_mob_count = mob_count;
	if (fx_count > half_stats.max_fx_count) half_stats.max_fx_count = fx_count;
	half_stats.last_reason = mob_count && !mob_ok ? mob_reason : fx_reason;
	if (mob_count && !mob_ok) { half_stats.mob_fallback[mob_reason]++; half_stats.mob_block_bits |= (uint64_t)mob_block; }
	if (fx_count && !fx_ok) { half_stats.fx_fallback[fx_reason]++; half_stats.fx_block_bits |= (uint64_t)fx_block; }
	if (mob_ok && fx_ok) {
		half_scene_issue(cmd, pos, end, ISSUE_NON_HALF, first, pc_inside);
		mob_half_group(cmd, pos, end, mob_dir, mob_count, first, pc_inside); (*mob_used)++;
		fx_half_group(cmd, pos, end, fx_dir, fx_count, first, pc_inside); (*fx_used)++;
	} else if (mob_ok) {
		half_scene_issue(cmd, pos, end, ISSUE_NON_HALF, first, pc_inside);
		mob_half_group(cmd, pos, end, mob_dir, mob_count, first, pc_inside); (*mob_used)++;
		if (fx_count) {   /* particles after the mob composite: depth vs mob exact; whole at scene scale, never parity-thinned (kedip) */
			half_scene_issue(cmd, pos, end, ISSUE_FX_ONLY, first, pc_inside);
			if (half_fx_whole_fallback(fx_reason, fx_count)) {
				half_stats.fx_whole_fallback += (uint64_t)fx_count;
				half_stats.fx_whole_by_reason[fx_reason] += (uint64_t)fx_count;
			}
		}
	} else if (fx_ok) {
		half_scene_issue(cmd, pos, end, ISSUE_NON_FX, first, pc_inside);
		fx_half_group(cmd, pos, end, fx_dir, fx_count, first, pc_inside); (*fx_used)++;
	} else {
		/* Kedip: every fx segment the layer cannot take issues
		 * whole at scene scale in original order -- light, large
		 * structurally-blocked (dir/cap/stencil), any count. No
		 * sequence-parity thinning remains in Reduced. */
		half_scene_issue(cmd, pos, end, ISSUE_ALL, first, pc_inside);
		if (half_fx_whole_fallback(fx_reason, fx_count)) {
			half_stats.fx_whole_fallback += (uint64_t)fx_count;
			half_stats.fx_whole_by_reason[fx_reason] += (uint64_t)fx_count;
		}
	}
	return 1;
}
static void batch_flush_body(const char *why) {
	ring_dedup_reset(&ring_dedup_tab);   /* v103: reuse never crosses a submit */
	fetch_join();
	fetch_coalesce();
	ring_unmap_all();   /* Senran v8: persistent ring maps end here, before any upload reads them */
	if (!batch.n && !batch.nev) return;   /* (events alone -- a scene whose views were built but whose draws never reached the GPU -- still go: their consumer may be a later scene) */
	hud_layout();
	for (int i = 0; i < batch.n; i++) if (pipeline_pending(batch.d[i].pipe)) build_wait(&batch.d[i].pipe->pending);   /* (gpu_overlap: recorded while building, all in flight at once) */
	uint64_t t0 = us_now();
	{ int i; for (i = 0; i < n_flush_why; i++) if (flush_why[i].why == why) break;
	  if (i == n_flush_why && n_flush_why < 16) { flush_why[n_flush_why].why = why; flush_why[n_flush_why++].n = 0; }
	  if (i < 16) flush_why[i].n++; }
	if (trace_sync()) fprintf(stderr, "gpu trace: flush %d draws, %d passes between them (%s) after %u gpu draws\n", batch.n, batch.nev, why, n_gpu_draws);
	n_batch_cmd++; n_batch_draws += (uint32_t)batch.n; v88c[V88_FLUSH]++;   /* v88 log-only */
	const char *pc_inside = 0;   /* what ended the scene's render pass inside this command buffer */
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
	t_acq += us_now() - t0;
	uint64_t tc0 = us_now();
	uint32_t vlo = ~0u, vhi = 0, ilo = ~0u, ihi = 0;   /* bytes; the fence below remembers them (ring_fence_add) */
	if (batch.n) {   /* the rings: the batch's draws took consecutive regions (a wrap flushes first), so one upload each covers them all -- alignment gaps between records included, harmless */
		for (int i = 0; i < batch.n; i++) {
			BatchDraw *b = &batch.d[i];
			if (b->vring_off < vlo) vlo = b->vring_off; if (b->vring_off + b->vbytes > vhi) vhi = b->vring_off + b->vbytes;
			if (b->indexed && !b->ibuf) { if (b->iring_off < ilo) ilo = b->iring_off; if (b->iring_off + b->ibytes > ihi) ihi = b->iring_off + b->ibytes; }
		}
		SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
		{ SDL_GPUTransferBufferLocation s = { .transfer_buffer = vring_xfer, .offset = vlo }; SDL_GPUBufferRegion r = { .buffer = vring, .offset = vlo, .size = vhi - vlo }; SDL_UploadToGPUBuffer(cp, &s, &r, false); mapped_stats.upload_vertex += vhi - vlo; }   /* its own region of the ring: nothing else in flight touches it */
		if (ihi > ilo) { SDL_GPUTransferBufferLocation s = { .transfer_buffer = iring_xfer, .offset = ilo }; SDL_GPUBufferRegion r = { .buffer = iring, .offset = ilo, .size = ihi - ilo }; SDL_UploadToGPUBuffer(cp, &s, &r, false); mapped_stats.upload_index += ihi - ilo; }
		if (bw_hi > bw_lo) { SDL_GPUTransferBufferLocation s = { .transfer_buffer = wring_xfer, .offset = 4 * bw_lo }; SDL_GPUBufferRegion r = { .buffer = wring, .offset = 4 * bw_lo, .size = 4 * (bw_hi - bw_lo) }; SDL_UploadToGPUBuffer(cp, &s, &r, false); mapped_stats.upload_ldst += 4u * (bw_hi - bw_lo); }   /* the windows this batch placed (a wrap flushes first: one region) */
		if (batch.nq) { SDL_GPUTransferBufferLocation s = { .transfer_buffer = qzero, .offset = 0 }; SDL_GPUBufferRegion r = { .buffer = qbuf, .offset = 0, .size = 4u * (uint32_t)batch.nq }; SDL_UploadToGPUBuffer(cp, &s, &r, false); }   /* its visibility counters from 0 */
		SDL_EndGPUCopyPass(cp);
	} else if (bw_hi > bw_lo) {   /* windows placed for draws that went to the software path after all: up anyway, a later draw may reuse them */
		SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
		SDL_GPUTransferBufferLocation s = { .transfer_buffer = wring_xfer, .offset = 4 * bw_lo }; SDL_GPUBufferRegion r = { .buffer = wring, .offset = 4 * bw_lo, .size = 4 * (bw_hi - bw_lo) }; SDL_UploadToGPUBuffer(cp, &s, &r, false); mapped_stats.upload_ldst += 4u * (bw_hi - bw_lo);
		SDL_EndGPUCopyPass(cp);
	}
	t_vbuf += us_now() - tc0;

	uint64_t tp0 = us_now(); uint32_t pass0 = n_batch_pass;
	int pos = 0, first = 1;   /* (the hoisted view passes, pos 0, come out of the loop before the scene's first render pass; a batch of events alone begins no render pass and leaves batch.color/depth unread) */
	const int sub3d_ok = batch.n && sub3d_decide(why) == SUB3D_OK;   /* v116: all-or-nothing per batch */
	const int half_ok = batch.n && half_decide(why, sub3d_ok);   /* vc217 mob-pct/particle-0.5x, never stacked on Render 3D */
	int half_mob_used = 0, half_fx_used = 0;
	int sub3d_depth_started = 0;
	for (int e = 0; e <= batch.nev; e++) {
		if (e < batch.nev && batch.ev[e].drop) continue;   /* merged into an earlier FRAGCOLOR copy: no pass split */
		int end = e < batch.nev ? batch.ev[e].pos : batch.n;
		while (pos < end) {   /* the scene's draws [pos, end): normal runs in the scene pass, mix groups through the 1x delta layer */
			if (half_ok) {   /* vc217: opaque segment up to the first barrier; composite before it/event */
				int seg = half_segment_end(pos, end);
				if (seg > pos && half_segment_process(cmd, pos, seg, &first, &pc_inside, &half_mob_used, &half_fx_used)) { pos = seg; continue; }
			}
			if (sub3d_ok && batch.d[pos].sub3d == SUB3D_3D) {
				int g = pos; while (g < end && batch.d[g].sub3d == SUB3D_3D) g++;
				sub3d_group(cmd, pos, g, &first, &pc_inside, &sub3d_depth_started);
				pos = g;
			} else if (batch.d[pos].mix && !batch.debug_clear) {
				int g = pos; while (g < end && batch.d[g].mix) g++;
				if (!mix_group(cmd, pos, g, &first, &pc_inside)) scene_pass(cmd, pos, g, &first, &pc_inside);
				pos = g;
			} else {
				int r = pos; while (r < end && (batch.debug_clear || !batch.d[r].mix) && !(sub3d_ok && batch.d[r].sub3d == SUB3D_3D) && !(half_ok && batch.d[r].half != HALF_NONE)) r++;   /* vc217: never swallow a tagged draw into a scene run */
				if (sub3d_ok) sub3d_stats.ui_draws += (uint64_t)(r - pos);
				scene_pass(cmd, pos, r, &first, &pc_inside);
				pos = r;
			}
		}
		if (e == batch.nev) break;
		BatchEvent *ev = &batch.ev[e];
		if (!ev->view && ev->fetch) { v88c[V88_FETCH_COPY]++; v88c[V88_FETCH_PX] += (uint64_t)ev->w * ev->h; }   /* v88 log-only: issued FRAGCOLOR copy + rect texels */
		if (!pc_inside) pc_inside = ev->view ? "view pass" : "fragcolor copy";
		if (ev->view) view_pass(cmd, ev->dst, ev->src, ev->from_depth, &ev->u);
		else if (fetch_blit()) {   /* the same copy as a blit (fetch_blit: Vulkan) */
			/* Senran v86: a copy covering the whole destination exactly needs no
			 * LOAD of the old contents (every texel is overwritten); a narrowed
			 * rect keeps LOAD (the rest of fetch_copy is still read). Depth/
			 * stencil load ops are untouched. RECOMP_FETCH_DONT_CARE=0: LOAD. */
			const int full = ev->dst_w && ev->x == 0 && ev->y == 0 && ev->w == ev->dst_w && ev->h == ev->dst_h;
			if (full) n_fetch_full++;
			const SDL_GPULoadOp fload = full && fetch_dontcare_on() ? SDL_GPU_LOADOP_DONT_CARE : SDL_GPU_LOADOP_LOAD;
			if (fload == SDL_GPU_LOADOP_DONT_CARE) n_fetch_dontcare++;
			SDL_GPUBlitInfo bl = { .source = { .texture = ev->src, .x = ev->x, .y = ev->y, .w = ev->w, .h = ev->h }, .destination = { .texture = ev->dst, .x = ev->x, .y = ev->y, .w = ev->w, .h = ev->h }, .load_op = fload, .filter = SDL_GPU_FILTER_NEAREST };
			SDL_BlitGPUTexture(cmd, &bl);
		} else {   /* the framebuffer copy the next draw's FRAGCOLOR reads: the colour target as every earlier draw left it */
			SDL_GPUCopyPass *fcp = SDL_BeginGPUCopyPass(cmd);
			SDL_GPUTextureLocation fsrc = { .texture = ev->src, .x = ev->x, .y = ev->y }, fdst = { .texture = ev->dst, .x = ev->x, .y = ev->y };
			SDL_CopyGPUTextureToTexture(fcp, &fsrc, &fdst, ev->w, ev->h, 1, false);
			SDL_EndGPUCopyPass(fcp);
		}
	}
	if (batch.mv && batch.depth) {   /* the motion pass (mv_on): this batch's motion draws again, into the scene's motion target, against its finished depth */
		int k = 0; for (int i = 0; i < batch.n; i++) k += batch.d[i].mv;
		if (k) {
			SDL_GPUColorTargetInfo mti = { .texture = batch.mv, .load_op = batch.mv_clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
			SDL_GPUDepthStencilTargetInfo mdt = { .texture = batch.depth, .load_op = SDL_GPU_LOADOP_LOAD, .stencil_load_op = SDL_GPU_LOADOP_LOAD,
				.store_op = SDL_GPU_STOREOP_STORE, .stencil_store_op = SDL_GPU_STOREOP_STORE };
			SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &mti, 1, &mdt);
			if (pass_count_on()) pc_other_pass(&pass_count);
			batch.mv_clear = 0;
			SDL_GPUGraphicsPipeline *lp = 0; const BatchDraw *last = 0; int ibound = 0; SDL_GPUBuffer *ibound_buf = 0;
			for (int i = 0; i < batch.n; i++) {
				BatchDraw *b = &batch.d[i];
				if (!b->mv || !b->pipe->pipe) continue;
				SDL_GPUGraphicsPipeline *mp = mv_pipeline(b->pipe);
				if (!mp) continue;
				if (mp != lp) { SDL_BindGPUGraphicsPipeline(rp, mp); lp = mp; }
				if (!last || memcmp(&last->vp, &b->vp, sizeof b->vp)) SDL_SetGPUViewport(rp, &b->vp);
				if (!last || memcmp(&last->sc, &b->sc, sizeof b->sc)) SDL_SetGPUScissor(rp, &b->sc);
				if (!last || last->wring != b->wring || last->nsbuf != b->nsbuf || last->vbuf != b->vbuf) { SDL_GPUBuffer *vb = b->vbuf ? b->vbuf : vring; SDL_GPUBuffer *sbufs[2] = { vb, b->wring ? wring : vb }; SDL_BindGPUVertexStorageBuffers(rp, 0, sbufs, (uint32_t)b->nsbuf); }
				uniform_push(cmd, 0, 0, &b->vu, last ? &last->vu : 0);
				uniform_push(cmd, 0, uniform_slim_on() ? 2 : 1, &b->pvu, last ? &last->pvu : 0); /* prev SA+tail slots 2/3 slim */
				if (b->nvtsb && (!last || last->nvtsb != b->nvtsb || memcmp(last->vtsb, b->vtsb, (size_t)b->nvtsb * sizeof b->vtsb[0]))) SDL_BindGPUVertexSamplers(rp, 0, b->vtsb, (uint32_t)b->nvtsb);
				if (b->indexed) {
					{ SDL_GPUBuffer *want_ib = b->ibuf ? b->ibuf : iring; if (ibound != b->isize || ibound_buf != want_ib) { SDL_GPUBufferBinding ib = { .buffer = want_ib }; SDL_BindGPUIndexBuffer(rp, &ib, b->isize == 2 ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT); ibound = b->isize; ibound_buf = want_ib; } }
					SDL_DrawGPUIndexedPrimitives(rp, b->nidx, 1, b->iring_off / (uint32_t)b->isize, (int32_t)b->first_vertex, 0);
				} else SDL_DrawGPUPrimitives(rp, b->nidx, 1, b->first_vertex, 0);
				last = b; n_mv_draws++;
			}
			SDL_EndGPURenderPass(rp);
		}
	}
	{ uint64_t tp1 = us_now(); t_pass += tp1 - tp0; if (record_stats_on()) rec_stats.t_issue += tp1 - tp0; }
	if (serial_gap_on()) sg_submit(&serial_gap, plat_now_us(), (uint32_t)batch.n, n_batch_pass - pass0);
	{ uint64_t ts0 = us_now(); SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd); t_submit += us_now() - ts0; ring_fence_add(f, vlo / 4, vhi / 4, ilo == ~0u ? 0 : ilo / 4, ilo == ~0u ? 0 : ihi / 4, bwr_lo == ~0u ? 0 : bwr_lo, bwr_hi); }
	bw_lo = bwr_lo = ~0u; bw_hi = bwr_hi = 0;
	vis_download();
	if (pass_count_on()) pc_flush(&pass_count, why, batch.n);
	if (fence_stats_on()) {   /* RECOMP_GPU_FENCE_STATS: a mark after every scene submit (see fence_mark); tagged with what this command buffer held */
		int nv = 0, nf = 0, nh = 0; for (int i = 0; i < batch.nev; i++) { if (batch.ev[i].view) { nv++; nh += batch.ev[i].hoisted; } else nf++; }
		snprintf(fm_tag, sizeof fm_tag, "tgt %#x fmt %#x %ux%u rt %ux%u ms%ux%u ds %#x fmt %#x ld%d st%d: %d draws %u passes %d views %d fetchcopies (%s)%s", scene_target.data, scene_target.format, scene_target.width, scene_target.height, scene_target.rt_width, scene_target.rt_height, scene_target.ms_x, scene_target.ms_y, scene_target.ds_data, scene_target.ds_format, scene_target.ds_force_load, scene_target.ds_force_store, batch.n, n_batch_pass - pass0, nv, nf, why, nh ? " hoisted" : "");
		fence_mark(0);
	}
	batch.n = batch.nev = 0; batch.nq = 0; batch.mv = 0; batch.mv_clear = 0; batch.nhud = 0;
	t_flush += us_now() - t0; t_total += us_now() - t0;
}

/* RECOMP_GFX_CHECK=1: after each GPU draw, run the exact same draw through the software path on
 * its own copy of the pre-draw target (snapshotted by the caller, in the target's own raw format,
 * right after the two were last agreed to be in sync) and diff the two results -- the software
 * path stays the reference the GPU path is checked against everywhere else, so this is just that
 * same check applied mechanically, per draw, instead of only by eye on a whole presented frame.
 * Reports only the first divergent draw for the whole run (this is meant to localise the first
 * bug, not enumerate every pixel of every later one it causes). */
static int gfx_check_on(void) { static int c = -1; if (c < 0) c = getenv("RECOMP_GFX_CHECK") != 0; return c; }
static int gfx_check_reported, full_reported;
/* RECOMP_GFX_CHECK=rgb: ignore alpha (a target that is only ever presented never shows it, and an
 * alpha-only difference in a clear otherwise stops the check before any visible divergence) */
static int gfx_check_channels(void) { static int n = 0; if (!n) { const char *e = getenv("RECOMP_GFX_CHECK"); n = e && !strcmp(e, "rgb") ? 3 : 4; } return n; }
static void gfx_check_draw(const GfxDraw *d, TargetEntry *e, int has_depth, const uint8_t *pre_raw, uint32_t pre_bytes) {
	if (gfx_check_reported >= 400 && full_reported) return;
	uint32_t n4 = 4u * e->width * e->height;
	uint8_t *gpu_rgba = malloc(n4);
	target_download_to_buffer(e, gpu_rgba);   /* the GPU's own result for this draw, straight off the texture -- doesn't touch guest memory */

	uint8_t *post_raw = malloc(pre_bytes); memcpy(post_raw, G(e->addr), pre_bytes);   /* whatever the real run currently has there (likely still pre_raw: only GPU draws touch guest memory via explicit syncs) */
	memcpy(G(e->addr), pre_raw, pre_bytes);   /* the agreed-upon starting point */
	/* textures that are live GPU render targets: the software draw reads them from guest memory */
	for (int u = 0; u < 16; u++) if (d->tex[u].data) for (int ti = 0; ti < ntargets; ti++)
		if (targets[ti].addr == d->tex[u].data && &targets[ti] != e) target_sync_for_cpu(&targets[ti]);
	GfxTarget gt = target_entry_as_gfx(e); gt.depth = has_depth;
	/* gfx_soft_draw's render() reads file-scope scene state (the colour target, the depth/stencil
	 * buffer) that only gfx_soft_begin_scene sets up -- in RECOMP_GFX=gpu that call never otherwise
	 * happens, so without this the "software reference" draw was a silent no-op (record_tri bails
	 * on scene_target.data==0) and soft_rgba below decoded the PRE-draw state, not a real render.
	 * NOTE: this resets the depth/stencil buffer to its cleared state rather than replaying this
	 * scene's actual accumulated depth history, so a depth-tested (not ALWAYS) draw deep in a 3D
	 * scene can still read as a false divergence here; good enough for the opaque/ALWAYS UI draws
	 * this is first catching, revisit if later reports turn out to be artifacts of this gap. */
	gfx_soft_begin_scene(&gt);
	gfx_soft_draw(d);                           /* same draw, software path, writing on top of that same starting point */
	gfx_soft_end_scene();                       /* the software path only records triangles at draw time; its flush rasterises them */
	uint8_t *soft_rgba = malloc(n4);
	gfx_decode_target_rgba8(&gt, soft_rgba);
	memcpy(G(e->addr), post_raw, pre_bytes);   /* restore: the GPU path stays authoritative for the real run */
	free(post_raw);

	int x0 = -1, y0 = -1, x1 = -1, y1 = -1, ndiff = 0;
	const int tol = 12;   /* absorbs float-path rounding, not a real divergence (both sides already decode through the same gfx_decode_target_rgba8) */
	for (uint32_t y = 0; y < e->height; y++) for (uint32_t x = 0; x < e->width; x++) {
		const uint8_t *a = gpu_rgba + 4 * (y * e->width + x), *b = soft_rgba + 4 * (y * e->width + x);
		int diff = 0; for (int k = 0; k < gfx_check_channels(); k++) if (abs((int)a[k] - (int)b[k]) > tol) diff = 1;
		if (!diff) continue;
		ndiff++;
		if (x0 < 0 || (int)x < x0) x0 = (int)x; if ((int)x > x1) x1 = (int)x;
		if (y0 < 0 || (int)y < y0) y0 = (int)y; if ((int)y > y1) y1 = (int)y;
	}
	/* RECOMP_GFX_CHECK_FPROG=<addr>: the full report (with image dumps) goes to the first divergent
	 * draw of that fragment program instead of the first divergent draw overall */
	static long want_fp = -2; if (want_fp == -2) { const char *e = getenv("RECOMP_GFX_CHECK_FPROG"); want_fp = e ? strtol(e, 0, 16) : -1; }
	static int full_done; int full = ndiff && !full_done && (want_fp < 0 || (uint32_t)want_fp == d->fprog);
	if (full) full_done = full_reported = 1;
	if (ndiff && !full && gfx_check_reported++ >= 0) {   /* the rest: one line per divergent draw */
		const GfxTexture *t0 = d->tex[0].data ? &d->tex[0] : 0;
		fprintf(stderr, "RECOMP_GFX_CHECK: also divergent -- vprog=%#x fprog=%#x target=%#x fmt=%#x blend=%d depth=%u/%d  %d px, bbox (%d,%d)-(%d,%d)  tex0 %s%#x\n",
		        d->vprog, d->fprog, e->addr, e->format, d->blend.present, d->depth_func, d->depth_write, ndiff, x0, y0, x1, y1,
		        t0 ? "fmt " : "", t0 ? t0->format : 0);
		ndiff = 0;
	}
	if (ndiff) {
		fprintf(stderr, "RECOMP_GFX_CHECK: first divergent draw -- vprog=%#x fprog=%#x target=%#x %ux%u fmt=%#x\n"
		                "  blend=%d depth_func=%u depth_write=%d stencil_func=%u cull=%d\n"
		                "  %d/%u pixels differ (tol %d), bbox (%d,%d)-(%d,%d)\n",
		        d->vprog, d->fprog, e->addr, e->width, e->height, e->format,
		        d->blend.present, d->depth_func, d->depth_write, d->stencil_func, d->cull,
		        ndiff, e->width * e->height, tol, x0, y0, x1, y1);
		FILE *f = fopen("/tmp/gfxcheck_gpu.ppm", "wb");
		if (f) { fprintf(f, "P6\n%u %u\n255\n", e->width, e->height); for (uint32_t i = 0; i < e->width * e->height; i++) fwrite(gpu_rgba + 4 * i, 1, 3, f); fclose(f); }
		f = fopen("/tmp/gfxcheck_soft.ppm", "wb");
		if (f) { fprintf(f, "P6\n%u %u\n255\n", e->width, e->height); for (uint32_t i = 0; i < e->width * e->height; i++) fwrite(soft_rgba + 4 * i, 1, 3, f); fclose(f); }
		fprintf(stderr, "  saved /tmp/gfxcheck_gpu.ppm, /tmp/gfxcheck_soft.ppm\n");
		/* the textures it could read, decoded as the software path sees them (/tmp/gfxcheck_tex<unit>.ppm),
		 * and which one the GPU path would bind instead if the address is a live render target */
		for (int u = 0; u < 16; u++) {
			const GfxTexture *t = &d->tex[u];
			if (!t->data || !t->width || !t->height) continue;
			int live = 0; for (int ti = 0; ti < ntargets; ti++) if (targets[ti].addr == t->data) live = 1;
			fprintf(stderr, "  tex unit %d: data %#x fmt %#x %ux%u u_mode %#x v_mode %#x%s\n", u, t->data, t->format, t->width, t->height,
			        t->u_mode, t->v_mode, live ? "  [live GPU render target: GPU samples its colour texture]" : "");
			uint8_t *rgba = malloc(4u * t->width * t->height); gfx_decode_texture_rgba8(t, rgba);
			char path[64]; snprintf(path, sizeof path, "/tmp/gfxcheck_tex%d.ppm", u);
			FILE *tf = fopen(path, "wb");
			if (tf) { fprintf(tf, "P6\n%u %u\n255\n", t->width, t->height); for (uint32_t i = 0; i < (uint32_t)t->width * t->height; i++) fwrite(rgba + 4 * i, 1, 3, tf); fclose(tf); }
			free(rgba);
		}
		{   /* the interpreter's clip-space positions for the first vertices, to set against where the GPU drew */
			const UsseProgram *vp = usse_get(d->vprog);
			UsseDraw vd = {0}; UsseInst in;
			usse_setup_registers(vp, &vd, d->vuniforms, d->vubuf);
			memset(&in, 0, sizeof in); usse_run_secondary(vp, &in, &vd);
			fprintf(stderr, "  prim %u count %u; interpreter positions:", d->prim, d->count);
			for (uint32_t i = 0; i < d->count && i < 6; i++) {
				gfx_fetch_vertex_pa(d, usse_vertex_layout(vp), index_at(d, i), &in);
				usse_run_primary(vp, &in, &vd, 0, 0);
				fprintf(stderr, " (%g %g %g %g)", in.o[0].f, in.o[1].f, in.o[2].f, in.o[3].f);
			}
			fprintf(stderr, "\n");
		}
		{ const UsseFragLayout *fl = usse_fragment_layout(usse_get(d->fprog)); if (fl) for (int i = 0; i < fl->niters; i++) if (fl->iters[i].is_tex) fprintf(stderr, "  iterator %d samples unit %d into PA%d\n", i, fl->iters[i].tex_unit, fl->iters[i].pa); }
	}
	free(gpu_rgba); free(soft_rgba);
}

/* one draw on the CPU instead (a program the translator doesn't cover, a pipeline that couldn't be
 * made): the target synced down, the draw rasterised, the target synced back up. The software path
 * records triangles at draw time and rasterises them at its scene's flush -- a bare gfx_soft_draw
 * drew nothing (Unit 13's menu text went missing). Its depth buffer starts cleared: a depth-tested
 * fallback draw doesn't see this scene's GPU depth (fine for the overlays that need this so far) */
/* RECOMP_GPU_STATS=1: how many draws ran where, printed at present */
static struct { const char *why; uint32_t n; } fallback_why[8]; static int n_fallback_why;
/* the GPU targets holding bytes a draw reads from guest memory -- its uniform buffers and vertex streams (and,
 * with `textures`, its textures of both stages) starting inside one -- go down to it first, oldest first so the
 * newest land last (target_view's order). A software-path draw reads everything from guest memory: it sampled
 * Killzone's bloom atlas and quarter-res targets as whatever bytes were last downloaded there, and its
 * fragment programs that read the HDR scene through uniform buffers (LDST, draw 141 of frame 2400) read an
 * old frame. A GPU draw's SA words come from guest memory too (usse_setup_registers). The current scene's
 * target is the caller's (soft_fallback syncs it; a GPU draw reading its own target is undefined anyway). */
static void sync_draw_reads(const GfxDraw *d, int textures, const UsseProgram *fp) {   /* fp: a GPU draw's fragment program -- its uniform buffers it reaches only through LDST pointers are read from the GPU target itself (emit_ldst_target), no download */
	uint32_t a[80]; int n = 0;
	for (int i = 0; i < 14; i++) { if (d->vubuf[i]) a[n++] = d->vubuf[i]; if (d->fubuf[i] && (!fp || usse_buffer_words(fp, i))) a[n++] = d->fubuf[i]; }
	if (d->vuniforms) a[n++] = d->vuniforms;
	if (d->funiforms) a[n++] = d->funiforms;
	for (int i = 0; i < d->nstream && i < 16; i++) if (d->stream[i]) a[n++] = d->stream[i];
	if (textures) for (int u = 0; u < 16; u++) { if (d->tex[u].data) a[n++] = d->tex[u].data; if (d->vtex[u].data) a[n++] = d->vtex[u].data; }
	TargetEntry *list[MAXTARGET]; int nl = 0;
	for (int ti = 0; ti < ntargets; ti++) {
		TargetEntry *te = &targets[ti]; if (!te->color || !te->gpu_dirty || te == scene_entry) continue;
		GfxTarget tg = target_entry_as_gfx(te);
		uint32_t lo = te->addr, hi = lo + (uint32_t)gfx_target_bpp(&tg) * te->width * te->height;
		for (int k = 0; k < n; k++) if (a[k] >= lo && a[k] < hi) { list[nl++] = te; break; }
	}
	for (int x = 1; x < nl; x++) for (int y = x; y > 0 && list[y - 1]->gen > list[y]->gen; y--) { TargetEntry *t = list[y]; list[y] = list[y - 1]; list[y - 1] = t; }
	for (int k = 0; k < nl; k++) { sync_why = textures ? "(software draw input)" : "(draw uniforms/streams)"; target_sync_for_cpu(list[k]); }
}
/* the software path's stencil compare (gfx_soft.c's depth_pass on stencil values): ref OP stencil */
static int stencil_passes(uint32_t f, uint8_t ref, uint8_t st) {
	switch (f & 7) { case 0: return 0; case 1: return ref < st; case 2: return ref == st; case 3: return ref <= st; case 4: return ref > st; case 5: return ref != st; case 6: return ref >= st; default: return 1; }
}
static void soft_fallback(const GfxDraw *d, const char *why) {
	int skip = scene_entry == &scratch_entry;
	if (skip) why = "depth-only scene: draw skipped";   /* the software path's depth buffer isn't the GPU's: drawn there, it would be lost */
	/* a draw whose stencil test fails at every pixel on the software path does nothing there: each fallback is a software
	 * scene of its own whose stencil starts at the background value (no force-load) and is never stored (no force-store) --
	 * the marks the scene's earlier draws made are in the GPU's depth/stencil texture, which the CPU can't read. Skipped
	 * whole: no target download or upload. Killzone's edge mask (0x11337280) tests the marks 0x11337a20 made where the
	 * quarter-res effects buffer has edges and stores upsampling classes into the composite's stencil plane: ~8 ms a frame
	 * of round trips that never wrote a byte. (On the hardware it runs at the marked pixels; that needs it on the GPU.) */
	else if (scene_target.depth && (!scene_target.ds_data || (scene_target.ds_format & 0x00022000u))
	    && !(scene_target.ds_data && (scene_target.ds_force_load || scene_target.ds_force_store))
	    && !stencil_passes(d->stencil_func, d->stencil_ref & d->stencil_cmask, (scene_target.ds_data ? scene_target.ds_background_stencil : 0) & d->stencil_cmask)
	    && (!d->two_sided_stencil || !stencil_passes(d->back_stencil_func, d->stencil_ref & d->stencil_cmask,
	                                                 (scene_target.ds_data ? scene_target.ds_background_stencil : 0) & d->stencil_cmask)))
		why = "stencil test can't pass on the software path: draw skipped", skip = 1;
	gap_str(GAP_GPU_SOFT, why);   /* GAPS-01 (each draw, by reason) */
	__atomic_add_fetch(&n_fallback, 1, __ATOMIC_RELAXED); disp_note(DISP_SOFT);
	if (trace_sync()) fprintf(stderr, "gpu trace: software fallback (%s) after %u gpu draws, fprog %#x\n", why, n_gpu_draws, d->fprog);
	{ int i; for (i = 0; i < n_fallback_why; i++) if (fallback_why[i].why == why) break;
	  if (i == n_fallback_why && n_fallback_why < 8) { fallback_why[n_fallback_why].why = why; fallback_why[n_fallback_why++].n = 0; }   /* (a reason's count carried over from an earlier frame before this reset) */
	  if (i < 8) fallback_why[i].n++; }
	if (skip) return;
	target_sync_for_cpu(scene_entry);
	sync_draw_reads(d, 1, 0);
	gfx_soft_begin_scene(&scene_target);
	gfx_soft_draw(d);
	gfx_soft_end_scene();
	target_upload_from_guest(scene_entry);   /* keep the GPU texture consistent for any later GPU draw this scene, or present */
	scene_first_draw = 0;
}
/* ---- a draw's vertex data path. Default: the GPU-side fetch -- the raw vertex streams of the draw's index range [lo, hi]
 * are copied as they are into the vertex ring (one memcpy per stream), its 16-bit indices verbatim into the index ring, and
 * the vertex shader, specialised on the draw's attribute layout (usse_spirv.c's emit_vertex_fetch, usse_spirv.h's
 * UsseVfLayout), decodes each attribute itself. Before, the render thread converted every vertex of every draw into a PA
 * record through gfx_vertex_pack (9-10 ms of a 14 ms gfx_gpu_draw on Unit 13's shooting stretch: 190-200K records a frame)
 * and re-emitted the triangles as rebased 32-bit indices. The plan is the packer's own (gfx_vertex_packer_init's
 * GfxPackAttr list, slot by slot), so the shader builds the same words; a layout the packer calls `slow`, a draw whose copies
 * would exceed VF_MAX_BYTES or run past guest memory, or a sparse index range (the records are the cheaper upload) keeps
 * the packer and the PA-record shader variant. RECOMP_GPU_CPU_VFETCH=1: every draw on the packer, as before. Decided before
 * the vertex shader is looked up: the plan's hash is part of its key (ShaderEntry.layout_hash). */
static int cpu_vfetch(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_GPU_CPU_VFETCH") != 0; return v; }
#define VF_MAX_BYTES (8u << 20)
typedef struct {
	int gpu;                        /* 1: the streams go up raw, the shader fetches (vf/hash name its variant) */
	UsseVfLayout vf; uint32_t hash;
	uint32_t lo, hi, ntri, nidx;    /* the draw's index range and its triangles (3 indices each) */
	int nst; struct { int s; uint32_t src, bytes; } st[16];   /* the stream copies: guest address, byte count */
	uint32_t words;                 /* ring words every copy takes together (each 4-byte aligned, one slack word after it) */
} VfPlan;
static uint32_t hash32(const void *p, size_t n) { const uint8_t *b = p; uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; } return h; }
static uint32_t attr_bytes(uint8_t fmt) { switch (fmt) { case 9: case 10: return 4; case 6: case 3: case 7: case 2: case 8: return 2; default: return 1; } }   /* gfx_soft.c's attr_byte_size */
static void vf_plan(const GfxDraw *d, const UsseVertexLayout *vl, int npa, VfPlan *p) {
	memset(p, 0, sizeof *p);
	uint32_t n = d->count; p->ntri = gfx_prim_tris(d->prim, n); p->nidx = 3 * p->ntri;
	if (g_points_draw) { p->ntri = 2 * n; p->nidx = 6 * n; }   /* (a point is two triangles: the CPU packer, each point's record six times) */
	uint32_t lo = ~0u, hi = 0; const uint8_t *ib = G(d->indices);   /* the index range, both paths need it */
	if (d->index_format) for (uint32_t i = 0; i < n; i++) { uint32_t ix; memcpy(&ix, ib + 4 * i, 4); if (ix < lo) lo = ix; if (ix > hi) hi = ix; }
	else for (uint32_t i = 0; i < n; i++) { uint16_t ix; memcpy(&ix, ib + 2 * i, 2); if (ix < lo) lo = ix; if (ix > hi) hi = ix; }
	p->lo = lo; p->hi = hi;
	if (cpu_vfetch() || !p->ntri || g_points_draw) return;
	GfxVertexPacker pk; gfx_vertex_packer_init(&pk, d, vl, npa);
	if (pk.slow) return;
	UsseVfLayout *vf = &p->vf; int j = 0;   /* the packer's plan, attribute by attribute, plus the stream each one reads (its j-th slotted attribute) */
	for (int i = 0; i < d->nattr && j < pk.n; i++) {
		const GfxAttr *a = &d->attr[i];
		if (!usse_find_attr(vl, a->reg)) continue;
		const GfxPackAttr *q = &pk.a[j];
		if (a->stream >= 16 || q->base != d->stream[a->stream] + a->offset || q->stride != d->stride[a->stream]) return;   /* (never: the two walks agree) */
		vf->a[j] = (UsseVfAttr){ a->stream, a->offset, d->stride[a->stream], q->reg, q->fmt, q->comps, q->kind, q->dcomps, q->rawlen };
		j++;
	}
	if (j != pk.n) return;
	vf->n = pk.n; vf->npa = npa; vf->index_reg = pk.index_reg; vf->instance_reg = pk.instance_reg;
	for (int k = 0; k < vf->n; k++) {   /* each stream's record extent: the furthest byte an attribute reads */
		int st = vf->a[k].stream, m;
		for (m = 0; m < p->nst && p->st[m].s != st; m++);
		if (m == p->nst) { p->st[p->nst].s = st; p->st[p->nst].bytes = 0; p->nst++; }
		uint32_t ext = vf->a[k].offset + (vf->a[k].kind == 1 ? vf->a[k].rawlen : vf->a[k].comps * attr_bytes(vf->a[k].fmt));
		if (ext > p->st[m].bytes) p->st[m].bytes = ext;
	}
	uint64_t total = 0;
	for (int m = 0; m < p->nst; m++) {   /* the copy: records lo..hi of the stream, [lo*stride, hi*stride + extent) */
		int st = p->st[m].s; uint32_t stride = d->stride[st];
		uint64_t src = (uint64_t)d->stream[st] + (uint64_t)lo * stride, bytes = (uint64_t)(hi - lo) * stride + p->st[m].bytes;
		if (src + bytes > (1ull << 32)) return;   /* past the end of guest memory */
		p->st[m].src = (uint32_t)src; p->st[m].bytes = (uint32_t)bytes;
		total += bytes; p->words += (uint32_t)((bytes + 3) / 4) + 1;
	}
	if (total > VF_MAX_BYTES || hi - lo + 1 > 4u * p->nidx + 4096 || p->words > VRING_WORDS || p->nidx > IRING_WORDS) return;
	p->hash = hash32(vf, sizeof *vf) | 1;   /* (the struct was zeroed: its padding hashes alike) */
	p->gpu = 1;
}
/* the LDST ring's recent windows, by guest address: a draw whose window holds the same bytes as one already placed in
 * this lap of the ring reads that one (consecutive draws of one skinned mesh share their palette).
 * Senran/Mali v7: a window is the full 64 KB only on paper -- a bone palette is a few KB and the rest
 * of the window is zeros. v6 placed ~205 full windows a frame in a crowd (LDST ring wrap 0.4/frame
 * of a 512-window ring), each a 64 KB hash + 64 KB copy + 64 KB upload: vbuf_ms 10.4, half the draw
 * path. Now only the nonzero extent is hashed/copied/uploaded and the draw's window length is that
 * extent: reads past it return 0 in the shader (emit_ldst's inw check), exactly the guest bytes the
 * scan proved zero, so skinning is unchanged. A window whose tail is nonzero keeps its full extent.
 * RECOMP_LDST_TRIM=0 restores full 64 KB windows. The reuse cache grows 32 -> 512 entries (a crowd
 * has far more than 32 palettes; eviction forced re-placement of unchanged windows), and the hash
 * runs four independent lanes instead of one serial FNV chain. */
#define NLDSTWIN 512
typedef struct { uint32_t addr, off, extent; uint64_t lap, h0, h1; int set; } LdstWin;
static LdstWin ldst_win[NLDSTWIN]; static int ldst_win_next;
static uint64_t ldst_stat_n, ldst_stat_bytes, ldst_stat_copied, ldst_stat_placed; static uint32_t ldst_stat_max;
static int ldst_trim_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_LDST_TRIM"); v = e && *e && *e != '0'; } return v; }   /* Senran v8: trim OFF by default -- v7's log proved Senran windows are full (avg extent 65.4 KB of 64 KB), so the tail scan saved nothing; RECOMP_LDST_TRIM=1 re-enables it */
/* the window's nonzero extent in bytes (256..USSE_LDST_WINDOW, 16-aligned) and a 128-bit hash of it */
static int ldst_exact_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_LDST_EXACT"); v = !e || !*e || *e != '0'; } return v; }   /* Senran v9: exact-size LDST windows on; RECOMP_LDST_EXACT=0 restores blind 64 KB windows */
static void ldst_window_prepare(uint32_t addr, uint32_t cap, uint32_t *extent_out, uint64_t *h0, uint64_t *h1) {
	const uint64_t *w = (const uint64_t *)G(addr);
	uint32_t extent = USSE_LDST_WINDOW;
	if (cap && ldst_exact_on()) {   /* declared buffer end + 256 B margin (sub-word reads crossing the boundary), 256-aligned */
		extent = cap + 256; extent = (extent + 255) & ~255u;
		if (extent < 512) extent = 512;
		if (extent > USSE_LDST_WINDOW) extent = USSE_LDST_WINDOW;
	}
	if (ldst_trim_on()) {
		uint32_t full = extent; extent = 512;
		for (uint32_t end = full; end > 256; end -= 256) {   /* 256-byte blocks from the tail */
			uint64_t any = 0;
			for (uint32_t i = (end - 256) / 8; i < end / 8; i++) any |= w[i];
			/* one zero block of margin past the last nonzero: a sub-word read crossing the
			 * extent boundary then still extracts guest zeros, not the next window's bytes */
			if (any) { extent = end + 256 <= full ? end + 256 : full; break; }
		}
	}
	/* Senran v8: rotate-xor lanes + splitmix64 finalisation instead of a multiply per
	 * 8 bytes (8192 multiplies a window). Same job -- a 128-bit dirty check over the
	 * whole window, position-sensitive through the rotations -- at a fraction of the
	 * ALU cost; the read itself is the floor a shared-memory arena would remove. */
	uint64_t a0 = 1469598103934665603ull, a1 = a0 ^ 0x9e3779b97f4a7c15ull, b0 = 1099511628211ull, b1 = b0 ^ 0xc2b2ae3d27d4eb4full;
	uint32_t n = extent / 8, i = 0;
	for (; i + 4 <= n; i += 4) {
		a0 = ((a0 << 7) | (a0 >> 57)) ^ w[i];     a1 = ((a1 << 13) | (a1 >> 51)) ^ w[i + 1];
		b0 = ((b0 << 23) | (b0 >> 41)) ^ w[i + 2]; b1 = ((b1 << 37) | (b1 >> 27)) ^ w[i + 3];
	}
	for (; i < n; i++) a0 = ((a0 << 7) | (a0 >> 57)) ^ w[i];
	a0 ^= extent; b0 ^= (uint64_t)extent * 0x9e3779b97f4a7c15ull;
	a0 = (a0 ^ (a0 >> 30)) * 0xbf58476d1ce4e5b9ull; a0 = (a0 ^ (a0 >> 27)) * 0x94d049bb133111ebull; a0 ^= a0 >> 31;
	a1 = (a1 ^ (a1 >> 30)) * 0xbf58476d1ce4e5b9ull; a1 = (a1 ^ (a1 >> 27)) * 0x94d049bb133111ebull; a1 ^= a1 >> 31;
	b0 = (b0 ^ (b0 >> 30)) * 0xbf58476d1ce4e5b9ull; b0 = (b0 ^ (b0 >> 27)) * 0x94d049bb133111ebull; b0 ^= b0 >> 31;
	b1 = (b1 ^ (b1 >> 30)) * 0xbf58476d1ce4e5b9ull; b1 = (b1 ^ (b1 >> 27)) * 0x94d049bb133111ebull; b1 ^= b1 >> 31;
	*h0 = a0 ^ (a1 << 1); *h1 = b0 ^ (b1 << 1);
	*extent_out = extent;
	ldst_stat_n++; ldst_stat_bytes += extent; if (extent > ldst_stat_max) ldst_stat_max = extent;
	{ static int log = -1; if (log < 0) { const char *e = getenv("RECOMP_LDST_LOG"); log = e && *e && *e != '0'; }
	  if (log && ldst_stat_n % 20000 == 0)
		fprintf(stderr, "    ldst windows: %llu seen, %llu placed, %llu reused, avg extent %.0f B, max %u B, %llu MB copied (full windows would be %llu MB)\n",
		        (unsigned long long)ldst_stat_n, (unsigned long long)ldst_stat_placed,
		        (unsigned long long)(ldst_stat_n > ldst_stat_placed ? ldst_stat_n - ldst_stat_placed : 0),
		        (double)ldst_stat_bytes / (double)ldst_stat_n, ldst_stat_max,
		        (unsigned long long)(ldst_stat_copied >> 20), (unsigned long long)((ldst_stat_n * USSE_LDST_WINDOW) >> 20)); }
}
static LdstWin *ldst_memo;   /* Senran v8: last entry touched -- consecutive draws of one mesh share its palette, so the 512-entry scan usually ends here */
/* Senran v8 (EmuCoreV dedup idea, own implementation): open-addressing index addr -> cache
 * entry, so reuse/placed lookups stop scanning all 512 entries per window. An index slot
 * whose entry was evicted for another address simply misses and the linear scan decides;
 * reuse semantics are unchanged. */
#define NLDSTIDX 1024
static int ldst_idx[NLDSTIDX];   /* entry index + 1, 0 = empty */
static LdstWin *ldst_index_find(uint32_t addr) {
	uint32_t h = (addr * 2654435761u) >> 22;
	for (int k = 0; k < 16; k++) {
		int v = ldst_idx[(h + k) & (NLDSTIDX - 1)];
		if (!v) return 0;
		LdstWin *c = &ldst_win[v - 1];
		if (c->set && c->addr == addr) return c;
	}
	return 0;
}
static void ldst_index_put(uint32_t addr, LdstWin *c) {
	uint32_t h = (addr * 2654435761u) >> 22;
	for (int k = 0; k < 16; k++) {
		int *slot = &ldst_idx[(h + k) & (NLDSTIDX - 1)];
		if (!*slot || &ldst_win[*slot - 1] == c || !ldst_win[*slot - 1].set || ldst_win[*slot - 1].addr == addr) { *slot = (int)(c - ldst_win) + 1; return; }
	}
}
static uint32_t ldst_window_reuse(uint32_t addr, uint32_t extent, uint64_t h0, uint64_t h1) {
	if (ldst_memo && ldst_memo->set && ldst_memo->addr == addr && ldst_memo->lap == wring_lap && ldst_memo->extent == extent && ldst_memo->h0 == h0 && ldst_memo->h1 == h1) { n_ldst_reused++; mapped_stats.clean_reuse++; mapped_stats.clean_bytes += extent; mapped_note_size(extent); return ldst_memo->off; }
	{ LdstWin *c = ldst_index_find(addr);
	  if (c && c->lap == wring_lap && c->extent == extent && c->h0 == h0 && c->h1 == h1) { ldst_memo = c; n_ldst_reused++; mapped_stats.clean_reuse++; mapped_stats.clean_bytes += extent; mapped_note_size(extent); return c->off; }
	  if (c) return ~0u;   /* the address's entry exists but its bytes/lap differ: no other entry can match (placed replaces by address) */ }
	for (int i = 0; i < NLDSTWIN; i++) {
		LdstWin *c = &ldst_win[i];
		if (c->set && c->addr == addr && c->lap == wring_lap && c->extent == extent && c->h0 == h0 && c->h1 == h1) { ldst_memo = c; n_ldst_reused++; mapped_stats.clean_reuse++; mapped_stats.clean_bytes += extent; mapped_note_size(extent); return c->off; }
	}
	return ~0u;
}
static void ldst_window_placed(uint32_t addr, uint32_t off, uint32_t *dst, uint32_t extent, uint64_t h0, uint64_t h1) {
	LdstWin *c = ldst_memo && ldst_memo->set && ldst_memo->addr == addr ? ldst_memo : ldst_index_find(addr);
	for (int i = 0; i < NLDSTWIN && !c; i++) if (ldst_win[i].set && ldst_win[i].addr == addr) c = &ldst_win[i];   /* (the same address's older bytes: replaced) */
	if (!c) { c = &ldst_win[ldst_win_next]; ldst_win_next = (ldst_win_next + 1) % NLDSTWIN; }
	memcpy(dst, G(addr), extent);
	mapped_stats.memcpy_ldst += extent; mapped_note_size(extent);
	ldst_stat_copied += extent;
	c->addr = addr; c->off = off; c->extent = extent; c->h0 = h0; c->h1 = h1; c->lap = wring_lap; c->set = 1; ldst_memo = c; ldst_index_put(addr, c); n_ldst_new++; ldst_stat_placed++;
}
/* ---- the visibility test on the GPU (GfxDraw.vis_addr). SDL_GPU has no occlusion queries, so a draw with the test on is
 * preceded by a query draw: the same geometry, the draw's own depth and stencil tests with every write off, and a fragment
 * shader that runs after them ([[early_fragment_tests]]) and adds one to its counter in qbuf. A batch's counters are
 * zeroed in its copy pass, copied back by a command buffer submitted after it, and written to guest memory
 * (gfx_vis_write) when that one's fence has passed -- a frame or so after the scene, where the hardware writes them as
 * the scene finishes; Killzone's flares read them in their vertex programs, a frame late. Counted at the render scale,
 * so divided back to the guest's pixels. The fragment shader writes a buffer SDL binds for reading: Metal takes that as
 * it is, Vulkan with fragmentStoresAndAtomics (gfx_gpu_create_device asks for it); without, the counters stay as the
 * game left them. */
#define QSLOTS 256
typedef struct { SDL_GPUFence *f; SDL_GPUTransferBuffer *xb; int n; uint32_t addr[QSLOTS]; float div; int set;   /* div: texels a guest pixel (sx*sy in quarter units / 16; 2.25 at 1.5x, 0.25 at 0.5x) */   /* set: a SET test among them (vis_sync) */
	uint64_t seq; int ndef; uint32_t daddr[4], dval[4]; } VisPending;   /* ndef: the scene's fragment-phase writes, held back until the counts land (gfx_gpu_vis_defer) */
#define NVISP 8
static VisPending visp[NVISP]; static int visp_r, visp_n;
static uint64_t vis_seq, vis_kick_seq;   /* the newest batch of counts, and the one the next kick's notification follows (0: none since the last kick) */
static int vis_ndeferred;                 /* batches holding back a notification (atomic: gfx_gpu_vis_deferred reads it without the lock) */
static uint32_t n_def, n_def_wait, n_def_poll;   /* (RECOMP_GPU_STATS) notifications held back, and how many the game's wait / the poller completed */
static int vis_pending(void) { return visp_n; }
static int vis_pending_set(void) { for (int i = 0; i < visp_n; i++) if (visp[(visp_r + i) % NVISP].set) return 1; return 0; }
static SDL_GPUShader *query_fragment_shader(void) {
	static SDL_GPUShader *sh; static int tried;
	if (tried) return sh;
	tried = 1;
	const int msl = (SDL_GetGPUShaderFormats(gpu()) & SDL_GPU_SHADERFORMAT_MSL) != 0;
	if (!msl && !vk_fragment_stores) { fprintf(stderr, "    gpu: visibility tests need Metal or Vulkan's fragmentStoresAndAtomics: their counters are left as the game set them\n"); return 0; }
	static const char *query_msl = "#include <metal_stdlib>\nusing namespace metal;\nstruct QU { uint slot; };\n"
		"[[early_fragment_tests]] fragment void main0(constant QU &q [[buffer(0)]], device atomic_uint *counts [[buffer(1)]]) { atomic_fetch_add_explicit(&counts[q.slot], 1u, memory_order_relaxed); }\n";
	SDL_GPUShaderCreateInfo ci = {0};
	if (msl) { ci.code = (const Uint8 *)query_msl; ci.code_size = strlen(query_msl) + 1; ci.format = SDL_GPU_SHADERFORMAT_MSL; ci.entrypoint = "main0"; }
	else { ci.code = (const Uint8 *)vk_vis_query_frag; ci.code_size = sizeof vk_vis_query_frag; ci.format = SDL_GPU_SHADERFORMAT_SPIRV; ci.entrypoint = "main"; }   /* (runtime/gfx/shaders/vis_query.frag) */
	ci.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
	ci.num_uniform_buffers = 1; ci.num_storage_buffers = 1;   /* (Metal: the uniform at buffer 0, storage buffers after it; Vulkan: set 2 binding 0, set 3 binding 0) */
	sh = SDL_CreateGPUShader(gpu(), &ci);
	if (!sh) { fprintf(stderr, "    gpu: visibility query shader: %s (counters left as the game set them)\n", SDL_GetError()); return 0; }
	SDL_GPUBufferCreateInfo bci = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = 4 * QSLOTS };
	SDL_GPUTransferBufferCreateInfo zci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 4 * QSLOTS };
	qbuf = SDL_CreateGPUBuffer(gpu(), &bci); qzero = SDL_CreateGPUTransferBuffer(gpu(), &zci);
	if (qzero) { void *z = SDL_MapGPUTransferBuffer(gpu(), qzero, false); if (z) { memset(z, 0, 4 * QSLOTS); SDL_UnmapGPUTransferBuffer(gpu(), qzero); } }
	if (!qbuf || !qzero) { SDL_ReleaseGPUShader(gpu(), sh); sh = 0; }
	return sh;
}
typedef struct {
	const void *vse;
	int cull_sdl, has_depth, ckind, depth_ok, stencil_ok;
	uint32_t depth_func;
	uint8_t stencil_func, back_stencil_func, stencil_cmask;
	PipeEntry e;
} QueryPipe;
#define MAXQPIPE 1024
static QueryPipe qpipes[MAXQPIPE]; static int nqpipes;
static PipeEntry *query_pipeline(const GfxDraw *d, const ShaderEntry *vs, int has_depth, int ckind, int depth_ok, int stencil_ok, int cull_sdl) {
	SDL_GPUShader *fs = query_fragment_shader(); if (!fs) return 0;
	uint8_t sf = stencil_ok && has_depth ? d->stencil_func : 7;
	uint8_t bsf = stencil_ok && has_depth && d->two_sided_stencil ? d->back_stencil_func : sf;
	for (int i = 0; i < nqpipes; i++) { QueryPipe *q = &qpipes[i];
		if (q->vse == vs && q->cull_sdl == cull_sdl && q->has_depth == has_depth && q->ckind == ckind && q->depth_ok == depth_ok && q->stencil_ok == stencil_ok && q->depth_func == d->depth_func
		    && q->stencil_func == sf && q->back_stencil_func == bsf && q->stencil_cmask == d->stencil_cmask)
			return !pipeline_pending(&q->e) && q->e.pipe ? &q->e : 0; }   /* (still being built: no query this time, the counter keeps its last value) */
	if (nqpipes >= MAXQPIPE) { static int said; if (!said++) fprintf(stderr, "    gpu: the visibility-query pipeline table is full (%d): new queries keep their counters' last values\n", MAXQPIPE); return 0; }
	QueryPipe *q = &qpipes[nqpipes++]; memset(q, 0, sizeof *q);
	q->vse = vs; q->cull_sdl = cull_sdl; q->has_depth = has_depth; q->ckind = ckind; q->depth_ok = depth_ok; q->stencil_ok = stencil_ok; q->depth_func = d->depth_func;
	q->stencil_func = sf; q->back_stencil_func = bsf; q->stencil_cmask = d->stencil_cmask;
	SDL_GPUColorTargetDescription ctd = { .format = kind_format(ckind) }; ctd.blend_state.enable_color_write_mask = true; ctd.blend_state.color_write_mask = 0;
	SDL_GPUGraphicsPipelineCreateInfo ci = {0};
	ci.vertex_shader = vs->shader; ci.fragment_shader = fs; ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; ci.rasterizer_state.cull_mode = (SDL_GPUCullMode)cull_sdl; ci.rasterizer_state.front_face = GXM_FRONT_FACE; ci.rasterizer_state.enable_depth_clip = false;
	ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
	ci.depth_stencil_state.enable_depth_test = has_depth && depth_ok; ci.depth_stencil_state.enable_depth_write = false; ci.depth_stencil_state.compare_op = conv_cmp(d->depth_func);
	ci.depth_stencil_state.enable_stencil_test = sf != 7 || bsf != 7;   /* the test only: KEEP everywhere, nothing written */
	SDL_GPUStencilOpState fsos = { SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_KEEP, conv_cmp(sf) };
	SDL_GPUStencilOpState bsos = { SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_KEEP, SDL_GPU_STENCILOP_KEEP, conv_cmp(bsf) };
	ci.depth_stencil_state.front_stencil_state = fsos; ci.depth_stencil_state.back_stencil_state = bsos;
	ci.depth_stencil_state.compare_mask = d->stencil_cmask; ci.depth_stencil_state.write_mask = 0;
	ci.target_info.color_target_descriptions = &ctd; ci.target_info.num_color_targets = 1; ci.target_info.has_depth_stencil_target = has_depth; ci.target_info.depth_stencil_format = depth_format();
	/* built like every other pipeline (gpu_async: on a worker): a first-ever one is tens of ms, and a level's flares need
	 * dozens at once -- built here, Killzone's first frames with flares took 2-3 s each */
	BuildJob bj = { .is_pipe = 1, .pj = { &q->e, ci, ctd, d->vprog, d->fprog, us_now(), 0, (ShaderEntry *)vs } };   /* vse: a vertex shader still compiling (gpu_async) is waited for -- the pipeline was built without one, failed, and its tests went uncounted for good (Killzone: ~67 occlusion tests a frame, 2026-10-21) */
	q->e.pending = 1;
	if (!gpu_async() || !build_enqueue(&bj)) pipeline_build(&bj.pj);
	return !pipeline_pending(&q->e) && q->e.pipe ? &q->e : 0;
}
/* Senran v36: reuse the least-recently-used shader slot (see shader_cap). A slot is
 * evictable only when nothing can still reach it: not being built (pending), no
 * PipeEntry's vse/fse/mv_vse (batch draws reach shaders only through their pipe, and
 * mix_variant revalidates against its pipe's vse/fse), no QueryPipe's vse (its lookup
 * is by pointer: a reused slot would alias the old query pipeline). Recipe pointers
 * are cleared (state back to waiting, so a later recipes_step may rebuild it) rather
 * than pinning the slot forever. The SDL shader is released; pipelines that used it
 * are gone by the reference test above. 0: nothing evictable (caller grows/falls back). */
static ShaderEntry *shader_evict_slot(void) {
	static uint32_t ref_gen[MAXSHADER]; static uint32_t gen;
	if (++gen == 0) { memset(ref_gen, 0, sizeof ref_gen); gen = 1; }
	#define MARK(ptr) do { const ShaderEntry *s_ = (const ShaderEntry *)(ptr); if (s_ >= shaders && s_ < shaders + nshaders) ref_gen[s_ - shaders] = gen; } while (0)
	for (int i = 0; i < npipelines; i++) { MARK(pipelines[i].vse); MARK(pipelines[i].fse); MARK(pipelines[i].mv_vse); }
	for (int i = 0; i < nqpipes; i++) MARK(qpipes[i].vse);
	#undef MARK
	ShaderEntry *v = 0;
	for (int i = 0; i < nshaders; i++) { ShaderEntry *x = &shaders[i];
		if (ref_gen[i] == gen || shader_pending(x) || x->warm) continue;
		if (!v || x->used < v->used) v = x; }
	if (!v) return 0;
	int idx = (int)(v - shaders) + 1;
	for (int *link = &shader_head[shader_bucket(v->hash, v->hash2, v->layout_hash)]; *link; link = &shaders[*link - 1].hnext)
		if (*link == idx) { *link = v->hnext; break; }
	for (int i = 0; i < rc.nr; i++) if (rc.r[i].e == v) { rc.r[i].e = 0; if (rc.r[i].state == 1) rc.r[i].state = 0; }
	if (v->shader) SDL_ReleaseGPUShader(gpu(), v->shader);
	if (!n_shader_evictions++) fprintf(stderr, "    gpu: shader table at cap %d: least-recently-used unreferenced variants are released from now on (RECOMP_GPU_SHADER_CAP)\n", shader_cap());
	n_shader_evictions++;
	return v;   /* shader_new memsets and re-keys it */
}
static void vis_unknown(const GfxDraw *d);   /* (below) */
static uint32_t n_vis_queries;
static void vis_query_add(const GfxDraw *d, const ShaderEntry *vs, int has_depth, int ckind, int depth_ok, int stencil_ok, int cull_sdl) {   /* the draw just recorded (the batch's last) gets its query ahead of it */
	if (batch.nq >= QSLOTS) { vis_unknown(d); return; }
	PipeEntry *qp = query_pipeline(d, vs, has_depth, ckind, depth_ok, stencil_ok, cull_sdl); if (!qp) { vis_unknown(d); return; }   /* (its pipeline still being built, or none: no count this time) */
	batch_add(); BatchDraw *real = &batch.d[batch.n - 1], *q = &batch.d[batch.n - 2];   /* (batch_add may move the array) */
	*real = *q;   /* the draw moves up one; its copy in front becomes the query */
	int slot = batch.nq++; batch.qaddr[slot] = d->vis_addr; batch.qset[slot] = d->vis_set; n_vis_queries++;
	q->pipe = qp; q->ntsb = 0; q->qslot = slot; memset(&q->fu, 0, sizeof q->fu); memcpy(&q->fu, &slot, 4);
}
/* the counters copied back since: written to guest memory once their fence has passed (all of them with `wait`) */
static void vis_complete(int wait) {
	while (visp_n) {
		VisPending *p = &visp[visp_r];
		if (!wait && !SDL_QueryGPUFence(gpu(), p->f)) break;
		SDL_WaitForGPUFences(gpu(), true, &p->f, 1);
		const uint32_t *c = SDL_MapGPUTransferBuffer(gpu(), p->xb, false);
		if (c) {
			uint32_t addr[QSLOTS], sum[QSLOTS]; int n = 0;
			for (int k = 0; k < p->n; k++) { int j; for (j = 0; j < n && addr[j] != p->addr[k]; j++) {} if (j == n) { addr[n] = p->addr[k]; sum[n] = 0; n++; } sum[j] += c[k]; }
			SDL_UnmapGPUTransferBuffer(gpu(), p->xb);
			for (int j = 0; j < n; j++) gfx_vis_write(addr[j], sum[j] ? (uint32_t)((sum[j] + p->div - 1.0f) / p->div) : 0);
		}
		if (p->ndef) {   /* the scene's notification after its counts, as the GPU writes them: the game reads the counts once it says done */
			__atomic_thread_fence(__ATOMIC_RELEASE);
			for (int k = 0; k < p->ndef; k++) __atomic_store_n((uint32_t *)G(p->daddr[k]), p->dval[k], __ATOMIC_RELEASE);
			p->ndef = 0; __atomic_sub_fetch(&vis_ndeferred, 1, __ATOMIC_ACQ_REL);
			extern void (*gfx_kick_done_hook)(void); if (gfx_kick_done_hook) gfx_kick_done_hook();
		}
		SDL_ReleaseGPUFence(gpu(), p->f); p->f = 0;
		visp_r = (visp_r + 1) % NVISP; visp_n--;
	}
}
/* after a batch with queries is submitted: its counters into a download (its own command buffer, which runs after it) */
static void vis_download(void) {
	if (!batch.nq) return;
	if (visp_n == NVISP) vis_complete(1);   /* (the GPU NVISP batches behind: wait for them) */
	VisPending *p = &visp[(visp_r + visp_n) % NVISP];
	if (!p->xb) { SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = 4 * QSLOTS }; p->xb = SDL_CreateGPUTransferBuffer(gpu(), &xci); }
	if (!p->xb) { batch.nq = 0; return; }
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUBufferRegion r = { .buffer = qbuf, .offset = 0, .size = 4u * (uint32_t)batch.nq }; SDL_GPUTransferBufferLocation l = { .transfer_buffer = p->xb, .offset = 0 };
	SDL_DownloadFromGPUBuffer(cp, &r, &l);
	SDL_EndGPUCopyPass(cp);
	p->f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
	p->n = batch.nq; memcpy(p->addr, batch.qaddr, sizeof(uint32_t) * (size_t)batch.nq); p->div = scene_sx * scene_sy * 0.0625f; if (!(p->div > 0)) p->div = 1;
	p->set = 0; for (int k = 0; k < batch.nq; k++) p->set |= batch.qset[k];
	p->ndef = 0; p->seq = ++vis_seq;
	if (p->f) { visp_n++; vis_kick_seq = p->seq; }
	batch.nq = 0;
}
/* The scene's notification after its counts, without the render thread waiting for them (RECOMP_VIS_SYNC default, "defer").
 * The game reads a scene's visibility counts once its fragment notification says the scene is done (Killzone's flares:
 * the count is their brightness). The kick (gpu.c) writes a scene's notifications at once, the host having drawn it; when
 * that scene's counts are still on the GPU, its fragment-phase writes are handed here instead and written by vis_complete
 * right after the counts land. Nothing reads a stale count, and nothing waits unless the game does: its wait for the
 * notification (sceGpuSignalWait, gpu.c) completes them then, and a poller (gfx_dispatch.c) completes finished ones so
 * a game polling the word alone sees it too. 1: taken (the kick writes the rest), 0: write them now. */
int gfx_gpu_vis_defer(const uint32_t *addr, const uint32_t *val, int n) {
	if (vis_sync() != 3 || !vis_kick_seq || n <= 0 || n > 4) { vis_kick_seq = 0; return 0; }
	for (int i = 0; i < visp_n; i++) {
		VisPending *p = &visp[(visp_r + i) % NVISP];
		if (p->seq != vis_kick_seq) continue;
		for (int k = 0; k < n; k++) { p->daddr[k] = addr[k]; p->dval[k] = val[k]; }
		p->ndef = n; __atomic_add_fetch(&vis_ndeferred, 1, __ATOMIC_ACQ_REL); vis_kick_seq = 0; n_def++;
		return 1;
	}
	vis_kick_seq = 0; return 0;   /* (its counts already landed) */
}
int gfx_gpu_vis_deferred(void) { return __atomic_load_n(&vis_ndeferred, __ATOMIC_ACQUIRE); }
void gfx_gpu_vis_flush(int wait) {
	if (!gpu() || !visp_n) return;
	const int before = vis_ndeferred; vis_complete(wait); const int done = before - vis_ndeferred;
	if (wait) n_def_wait += (uint32_t)done; else n_def_poll += (uint32_t)done;
}
static uint32_t n_vis_unknown;   /* (RECOMP_GPU_STATS) a frame's visibility queries drawn, and SET tests answered visible unseen */
static void vis_unknown(const GfxDraw *d) { if (d->vis_addr && d->vis_set) { gfx_vis_write(d->vis_addr, 1); n_vis_unknown++; } }   /* a SET test (occlusion culling) this frame can't count: visible -- a 0 deletes the object (the popping of 2026-10-16) */
static void async_skip(const GfxDraw *d, const char *why) {   /* gpu_async: the draw waits for its build by not happening */
	n_async_skips++; vis_unknown(d); disp_note(DISP_SKIPPED);
	/* ...but it still writes its target, as far as which surface over that memory is newest goes: the target keeps its last
	 * frame's picture and views must go on taking it, not another target over the same memory that is now newer by write
	 * order. Uncharted's tonemap target is the memory of the next frame's other-format pass too; with its draw skipped the
	 * composite took that one, read as colour -- purple static for a few frames during movement (capture
	 * frame_3029, 2026-10-22: the live composite sampled the other pass's bytes; the replay, built in advance, was clean). */
	if (scene_entry && scene_entry != &scratch_entry) { scene_entry->gpu_dirty = 1; scene_entry->gen = ++write_clock; }
	if (trace_sync()) fprintf(stderr, "gpu trace: draw %#x/%#x skipped: %s\n", d->vprog, d->fprog, why);
}
/* gpu_async skips a draw whose shader or pipeline is still being built only on a target a scene drew into in the frame
 * before too: it is drawn again next frame, and the object shows up a frame or two late. A target drawn into now and then
 * -- a glyph atlas, a picture cached once -- keeps what is drawn into it, and a draw skipped there was lost for good:
 * Killzone rasterises each glyph into its font atlas the first time a string needs it, and its first menu text lost the
 * first seven ("T h i s g a m"), every boot, to the build of the glyph shader. Those draws wait for their build.
 * And only while the target still holds its own last frame: a scene that began by taking over another target's bytes at the
 * same memory (target_alias_sync: the same surface under another format of the same pixel size) would show those as its
 * own picture. Such a scene's draws wait too. */
static int skip_lossless(void) { return scene_entry && !scene_entry->alias_in && scene_entry->prev_drawn_frame && scene_entry->prev_drawn_frame + 1 >= scene_entry->drawn_frame; }
static uint64_t build_wait_since;   /* (atomic) when the render thread began waiting for a build (SDL_GetTicksNS), 0 none: gfx_gpu_build_status */
static uint64_t build_wait_total;   /* (atomic) all the waits so far, ns: a burst of short ones (a level's first load) adds up too */
static void build_wait(const int *pending) {
	uint64_t t0 = us_now();
	if (__atomic_load_n(pending, __ATOMIC_ACQUIRE)) __atomic_store_n(&build_wait_since, SDL_GetTicksNS() | 1, __ATOMIC_RELAXED);
	while (__atomic_load_n(pending, __ATOMIC_ACQUIRE)) usleep(100);
	const uint64_t w0 = __atomic_exchange_n(&build_wait_since, 0, __ATOMIC_RELAXED);
	if (w0) __atomic_add_fetch(&build_wait_total, SDL_GetTicksNS() - w0, __ATOMIC_RELAXED);
	t_shader += us_now() - t0;
}
/* for the window's "Compiling shaders" notice: how long the game has waited on a build so far (ms, 0 not waiting), all the
 * waits ever (ms, the current one included), and the shaders and pipelines queued or building on the workers */
/* ---- the shader recipes' loading and builds (see shader recipes, with get_shader) */
static uint64_t rc_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }   /* (us_now is 0 unless the stats are on) */
static pthread_mutex_t reg_m = PTHREAD_MUTEX_INITIALIZER; static uint32_t reg_q[1 << 14]; static int reg_qn;
/* hooks.c gxm_register, on the game thread registering it: sceGxmShaderPatcherRegisterProgram's GXP */
void gfx_gpu_program_registered(uint32_t gxp) {
	pthread_mutex_lock(&reg_m);
	if (reg_qn < (int)(sizeof reg_q / sizeof *reg_q)) reg_q[reg_qn++] = gxp;
	else { static int said; if (!said++) fprintf(stderr, "    gpu: shader recipes: over %d programs registered between two frames: the rest have no prebuild\n", reg_qn); }
	pthread_mutex_unlock(&reg_m);
}
static int parse_sa(const char *s, Recipe *r) {
	r->nsa = 0; if (!strcmp(s, "-")) return 1;
	while (*s) {
		unsigned i, u; int k;
		if (sscanf(s, "%x:%x%n", &i, &u, &k) != 2 || i > 255 || u > 255 || r->nsa >= 32) return 0;
		r->sa_idx[r->nsa] = (uint8_t)i; r->sa_unit[r->nsa++] = (uint8_t)u; s += k;
		if (*s == ',') s++; else if (*s) return 0;
	}
	return 1;
}
static int parse_vf(const char *s, Recipe *r) {
	UsseVfLayout *vf = &r->vf; memset(vf, 0, sizeof *vf); r->has_vf = 0;
	if (!strcmp(s, "-")) return 1;
	int n, npa, ir, inr, k;
	if (sscanf(s, "%d,%d,%d,%d%n", &n, &npa, &ir, &inr, &k) != 4 || n < 0 || n > 32) return 0;
	s += k;
	for (int j = 0; j < n; j++) {
		unsigned a[9];
		if (sscanf(s, "/%u,%u,%u,%u,%u,%u,%u,%u,%u%n", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5], &a[6], &a[7], &a[8], &k) != 9) return 0;
		vf->a[j] = (UsseVfAttr){ (uint16_t)a[0], (uint16_t)a[1], (uint16_t)a[2], (uint16_t)a[3], (uint8_t)a[4], (uint8_t)a[5], (uint8_t)a[6], (uint8_t)a[7], (uint8_t)a[8] };   /* (as vf_plan fills it: the hash covers the struct) */
		s += k;
	}
	if (*s) return 0;
	vf->n = n; vf->npa = npa; vf->index_reg = ir; vf->instance_reg = inr; r->has_vf = 1;
	return 1;
}
static int parse_shader(char *line, Recipe *r) {   /* "S <id> <text>": 0 if malformed or its id isn't its text's */
	unsigned long long id; char c, sa[1024], vf[4096]; int kind, points, fzero; unsigned h, h2, cube, snap;
	if (strlen(line) < 20 || line[18] != ' ' || sscanf(line + 2, "%16llx", &id) != 1) return 0;
	const char *text = line + 19;
	if (hash_bytes(text, strlen(text)) != id) return 0;
	if (sscanf(text, "%c %x %x %d %x %x %d %d %1023s %4095s", &c, &h, &h2, &kind, &cube, &snap, &points, &fzero, sa, vf) != 10 || (c != 'v' && c != 'f')) return 0;
	memset(r, 0, sizeof *r);
	r->id = id; r->is_frag = c == 'f'; r->hash = h; r->hash2 = c == 'f' && canon_vary_on() ? 0 : h2; r->kind = kind;   /* (a recipe from before canonical varyings: its pairing no longer matters) */ r->cube_mask = cube; r->snap_mask = snap; r->points = points; r->fzero = fzero;
	return parse_sa(sa, r) && parse_vf(vf, r);
}
static RecipeProg *rc_prog(uint32_t hash, int add) {   /* the programs the recipes name */
	if (!rc.prog) return 0;
	for (uint32_t i = (hash * 0x9E3779B1u) & (rc.prog_cap - 1); ; i = (i + 1) & (rc.prog_cap - 1)) {
		RecipeProg *p = &rc.prog[i];
		if (p->occ && p->hash == hash) return p;
		if (!p->occ) { if (!add) return 0; p->occ = 1; p->hash = hash; return p; }
	}
}
static char *rc_read(const char *path, size_t *len) {
	FILE *f = fopen(path, "rb"); if (!f) return 0;
	fseek(f, 0, SEEK_END); const long n = ftell(f); fseek(f, 0, SEEK_SET);
	char *b = n >= 0 && n < (1L << 30) ? malloc((size_t)n + 1) : 0;
	if (b && fread(b, 1, (size_t)n, f) == (size_t)n) { b[n] = 0; *len = (size_t)n; } else { free(b); b = 0; }
	fclose(f); return b;
}
static const char *shader_cache_dir(void); static void warm_open(const char *dir);   /* (the warm-up, below) */
static void prep_maybe_first_all(void);   /* vc217: first-play all-shader card (below) */
static void recipes_load(void) {   /* once, on the render thread: the shipped recipes and this machine's, and the file open for this session's */
	if (rc.state) return;
	rc.state = -1;
	const char *local = recipes_file(); if (!local) return;
	const char *shipped = getenv("RECOMP_SHADER_RECIPES_SHIPPED");
	const char *paths[2] = { shipped && *shipped ? shipped : 0, local };
	char *buf[2] = { 0, 0 }; size_t len[2] = { 0, 0 }; int local_ok = 0, nship = 0;
	const size_t hl = strlen(RECIPES_HEADER);
	for (int f = 0; f < 2; f++) {
		if (!paths[f] || !(buf[f] = rc_read(paths[f], &len[f]))) continue;
		if (len[f] > hl && !strncmp(buf[f], RECIPES_HEADER, hl) && buf[f][hl] == '\n') { if (f) local_ok = 1; continue; }
		if (f && len[f]) { char old[1200]; snprintf(old, sizeof old, "%s.old", local); rename(local, old); fprintf(stderr, "    gpu: shader recipes: %s is another version's (moved to %s): starting a new one\n", local, old); }
		else if (!f) fprintf(stderr, "    gpu: shader recipes: %s isn't this version's recipes: not used\n", paths[f]);
		free(buf[f]); buf[f] = 0; len[f] = 0;
	}
	char **lines = 0; int nl = 0, ns = 0, cap = 0, nship_lines = 0;   /* every line, NUL-terminated in place */
	for (int f = 0; f < 2; f++) {
		if (!buf[f]) continue;
		for (char *p = buf[f] + hl + 1, *end = buf[f] + len[f]; p < end; ) {
			char *nlp = memchr(p, '\n', (size_t)(end - p)); if (!nlp) break;   /* (a last line cut short: a session that ended mid-write) */
			*nlp = 0;
			if (nl == cap) { cap = cap ? 2 * cap : 4096; char **n2 = realloc(lines, cap * sizeof *n2); if (!n2) break; lines = n2; }
			lines[nl++] = p; ns += p[0] == 'S'; p = nlp + 1;
		}
		if (!f) nship_lines = nl;
	}
	uint32_t idcap = 64; while (idcap < 2u * (uint32_t)ns + 64) idcap *= 2;
	struct { uint64_t id; int ix; } *ids = calloc(idcap, sizeof *ids);
	rc.r = calloc((size_t)ns + 1, sizeof *rc.r);
	if (!ids || !rc.r) { free(ids); free(lines); free(buf[0]); free(buf[1]); return; }
	for (int i = 0; i < nl; i++) {   /* the shaders, then the pipelines between them */
		if (lines[i][0] != 'S' || lines[i][1] != ' ') continue;
		Recipe *r = &rc.r[rc.nr];
		if (!parse_shader(lines[i], r) || !rc_set_add(r->id)) continue;
		uint32_t k = (uint32_t)(r->id ^ r->id >> 32) & (idcap - 1); while (ids[k].id) k = (k + 1) & (idcap - 1);
		ids[k].id = r->id; ids[k].ix = rc.nr++; nship += i < nship_lines;
	}
	for (int i = 0; i < nl; i++) {
		if (lines[i][0] != 'P' || lines[i][1] != ' ') continue;
		unsigned long long a, b; int32_t v[NPV]; int k = 0, n;
		if (sscanf(lines[i], "P %16llx %16llx%n", &a, &b, &n) != 2) continue;
		const char *s = lines[i] + n;
		for (; k < NPV; k++) { int m; if (sscanf(s, " %d%n", &v[k], &m) != 1) break; s += m; }
		if (k < NPV || *s || !rc_set_add(hash_bytes(lines[i], strlen(lines[i])) ^ 0x5049ull << 48)) continue;
		int ia = -1, ib = -1;
		for (uint32_t j = (uint32_t)(a ^ a >> 32) & (idcap - 1); ids[j].id; j = (j + 1) & (idcap - 1)) if (ids[j].id == a) { ia = ids[j].ix; break; }
		for (uint32_t j = (uint32_t)(b ^ b >> 32) & (idcap - 1); ids[j].id; j = (j + 1) & (idcap - 1)) if (ids[j].id == b) { ib = ids[j].ix; break; }
		if (ia < 0 || ib < 0 || rc.r[ia].is_frag || !rc.r[ib].is_frag) continue;
		if (!(rc.np & 1023)) { PipeRecipe *p2 = realloc(rc.p, (rc.np + 1024) * sizeof *p2); PipeLink *l2 = realloc(rc.l, (2 * rc.np + 2048) * sizeof *l2); if (p2) rc.p = p2; if (l2) rc.l = l2; if (!p2 || !l2) break; }
		PipeRecipe *q = &rc.p[rc.np]; *q = (PipeRecipe){ .vs = ia, .fs = ib }; memcpy(q->v, v, sizeof v);   /* (all of it: rc.p grows by realloc, and a warm-up flag left from the heap -- wdone -- skipped up to 2 of 3 pipelines, a number that changed run to run) */
		rc.l[rc.nl] = (PipeLink){ rc.np, rc.r[ia].pipes }; rc.r[ia].pipes = ++rc.nl;
		rc.l[rc.nl] = (PipeLink){ rc.np, rc.r[ib].pipes }; rc.r[ib].pipes = ++rc.nl;
		rc.np++;
	}
	free(ids); free(lines); free(buf[0]); free(buf[1]);
	/* the programs they name: each one's recipes, found when the game registers it */
	for (rc.prog_cap = 64; rc.prog_cap < 4u * (uint32_t)rc.nr + 64; rc.prog_cap *= 2) {}
	rc.prog = calloc(rc.prog_cap, sizeof *rc.prog); rc.use = calloc(2 * (size_t)rc.nr + 1, sizeof *rc.use);
	if (!rc.prog || !rc.use) { free(rc.prog); rc.prog = 0; rc.nr = rc.np = 0; }
	for (int i = 0; i < rc.nr; i++) { rc_prog(rc.r[i].hash, 1)->nuse++; if (rc.r[i].is_frag && rc.r[i].hash2) rc_prog(rc.r[i].hash2, 1)->nuse++; }
	int at = 0;
	for (uint32_t i = 0; rc.prog && i < rc.prog_cap; i++) if (rc.prog[i].occ) { rc.prog[i].use = at; at += rc.prog[i].nuse; }
	for (int i = 0; i < rc.nr; i++) {
		RecipeProg *p = rc_prog(rc.r[i].hash, 0); rc.use[p->use + p->fill++] = i;
		if (rc.r[i].is_frag && rc.r[i].hash2) { p = rc_prog(rc.r[i].hash2, 0); rc.use[p->use + p->fill++] = i; }
	}
	/* this session's records go on the end of the local file (a new one if it was missing or another version's) */
	rc.fd = open(local, O_WRONLY | O_CREAT | O_APPEND | (local_ok ? 0 : O_TRUNC), 0644);
	if (rc.fd < 0) fprintf(stderr, "    gpu: shader recipes: cannot open %s (%s): not recording\n", local, strerror(errno));
	else if (!local_ok) { char h[64]; const int n = snprintf(h, sizeof h, "%s\n", RECIPES_HEADER); if (write(rc.fd, h, (size_t)n) != n) { close(rc.fd); rc.fd = -1; } }
	else { struct stat st; char last = '\n'; if (!fstat(rc.fd, &st) && st.st_size > 0) { int r2 = open(local, O_RDONLY); if (r2 >= 0) { if (pread(r2, &last, 1, st.st_size - 1) != 1) last = '\n'; close(r2); } }
		if (last != '\n' && write(rc.fd, "\n", 1) != 1) { close(rc.fd); rc.fd = -1; } }   /* (after a line cut short) */
	rc.state = 1;
	fprintf(stderr, "    gpu: shader recipes: %d shaders and %d pipelines (%d shaders from %s)%s\n", rc.nr, rc.np, nship, paths[0] ? paths[0] : "no shipped set", rc.fd < 0 ? ", not recording" : "");
	/* the loader: the recipes' programs out of the game's own files (gxp_index.c), for the warm-up (recipes_warm) */
	const char *off = getenv("RECOMP_SHADER_LOADER"), *cache = shader_cache_dir();
	char app0[1024], p[1100]; snprintf(p, sizeof p, "%s/app0", getenv("RECOMP_FS") ? getenv("RECOMP_FS") : "fs");
	uint32_t *want = malloc((2 * (size_t)rc.nr + 1) * sizeof *want); int nwant = 0;
	if (want && (rc.nr || predict_on()) && cache && !(off && *off == '0') && realpath(p, app0) && !(mkdir(cache, 0755) && errno != EEXIST)) {
		for (int i = 0; i < rc.nr; i++) { want[nwant++] = rc.r[i].hash; if (rc.r[i].is_frag && rc.r[i].hash2) want[nwant++] = rc.r[i].hash2; }
		warm_open(cache);
		gxp_index_start(app0, cache, predict_on() ? 0 : want, nwant);   /* (predicting: every program in the files) */
		rc.warm_phase = 1;
		prep_maybe_first_all();   /* vc217: pause under the card until every shader is compiled, first time only */
	}
	free(want);
}
static void rc_registered(uint32_t addr) {   /* a program the game registered: the recipes that name it, to try */
	if (!addr || memcmp(G(addr), "GXP", 4)) return;
	uint32_t size; const uint32_t h = usse_content_hash(addr, &size); RecipeProg *p = rc_prog(h, 0);
	if (!p) {   /* (no recipe: its predicted shader, after the recipes' work) */
		static int on = -1; if (on < 0) { const char *e = getenv("RECOMP_SHADER_PREDICT_REGISTERED"); on = !(e && *e == '0'); }   /* (=0: left to the predicted pass) */
		if (!on || !predict_on()) return;
		if (rc.npreg == rc.preg_cap) { int c = rc.preg_cap ? rc.preg_cap * 2 : 4096; uint32_t (*q)[2] = realloc(rc.preg, c * sizeof *q); if (!q) return; rc.preg = q; rc.preg_cap = c; }
		rc.preg[rc.npreg][0] = addr; rc.preg[rc.npreg][1] = h; rc.npreg++;
		return;
	}
	p->addr = addr; rc.regs++;
	if (rc.nwork + p->nuse > rc.work_cap) { int c = rc.work_cap ? rc.work_cap : 4096; while (c < rc.nwork + p->nuse) c *= 2; int *w = realloc(rc.work, c * sizeof *w); if (!w) return; rc.work = w; rc.work_cap = c; }
	for (int k = 0; k < p->nuse; k++) rc.work[rc.nwork++] = rc.use[p->use + k];
}
static void draw_of_state(const int32_t v[NPV], GfxDraw *d) {   /* the GfxDraw fields of pipe_state's record */
	memset(d, 0, sizeof *d);
	d->cull = v[0]; d->depth_write = v[7]; d->depth_func = (uint32_t)v[8];
	d->two_sided_stencil = (uint8_t)((v[9] >> 16) & 1);
	d->stencil_func = (uint8_t)v[9]; d->stencil_fail = (uint8_t)v[10]; d->depth_fail = (uint8_t)v[11]; d->depth_pass = (uint8_t)v[12];
	d->back_stencil_func = d->two_sided_stencil ? (uint8_t)(v[9] >> 8) : d->stencil_func;
	d->back_stencil_fail = d->two_sided_stencil ? (uint8_t)(v[10] >> 8) : d->stencil_fail;
	d->back_depth_fail = d->two_sided_stencil ? (uint8_t)(v[11] >> 8) : d->depth_fail;
	d->back_depth_pass = d->two_sided_stencil ? (uint8_t)(v[12] >> 8) : d->depth_pass;
	d->stencil_cmask = (uint8_t)v[13]; d->stencil_wmask = (uint8_t)v[14]; d->fp_disabled = (uint8_t)v[15];
	d->blend.present = v[16]; d->blend.mask = (uint8_t)v[17]; d->blend.color_func = (uint8_t)v[18]; d->blend.alpha_func = (uint8_t)v[19];
	d->blend.color_src = (uint8_t)v[20]; d->blend.color_dst = (uint8_t)v[21]; d->blend.alpha_src = (uint8_t)v[22]; d->blend.alpha_dst = (uint8_t)v[23];
	d->depth_bias_factor = (int8_t)v[24]; d->depth_bias_units = (int8_t)v[25];
}
static void recipe_try_pipe(int i) {
	PipeRecipe *q = &rc.p[i]; const Recipe *a = &rc.r[q->vs], *b = &rc.r[q->fs];
	if (q->done || a->state != 1 || b->state != 1) return;
	q->done = 1;
	if (npipelines >= MAXPIPE * 3 / 4) { rc.skipped++; return; }
	const int32_t *v = q->v; GfxDraw d; draw_of_state(v, &d);
	const uint32_t made = n_pipes_made;
	get_pipeline(&d, a->e, b->e, v[2], v[3], v[4], v[5], v[1], v[6] && null_fs_on() && null_fragment_shader() != 0, 1);
	if (n_pipes_made != made) rc.built_pp++; else rc.have++;
}
static void recipe_try(int i) {   /* built once its programs are registered (a fragment shader's vertex program too) */
	Recipe *r = &rc.r[i];
	if (r->state) return;
	const RecipeProg *b = rc_prog(r->hash, 0), *pr = r->is_frag && r->hash2 ? rc_prog(r->hash2, 0) : 0;
	if (!b || !b->addr || (r->is_frag && r->hash2 && (!pr || !pr->addr))) return;
	if ((r->snap_mask && !any_scaled()) || nshaders >= MAXSHADER * 3 / 4) { r->state = 2; rc.skipped++; return; }   /* (snap variants: a draw at 1x never wants them) */
	uint32_t size;
	if (usse_content_hash(b->addr, &size) != r->hash || (pr && usse_content_hash(pr->addr, &size) != r->hash2)) { rc.stale++; return; }   /* (unregistered since, its memory reused: it may be registered again) */
	const UsseProgram *prog = usse_get(b->addr), *vprog = pr ? usse_get(pr->addr) : 0;
	const UsseVertexLayout *vl = r->is_frag ? (vprog ? usse_vertex_layout(vprog) : 0) : usse_vertex_layout(prog); const UsseFragLayout *fl = r->is_frag ? usse_fragment_layout(prog) : 0;
	uint32_t sa[256]; memset(sa, 0, sizeof sa); for (int k = 0; k < r->nsa; k++) sa[r->sa_idx[k]] = r->sa_unit[k];
	usse_spirv_key(prog, fl, sa, &r->kind, &r->cube_mask, &r->snap_mask);   /* (get_shader's key) */
	const uint32_t layout_hash = r->has_vf ? hash32(&r->vf, sizeof r->vf) | 1 : 0;   /* (vf_plan's) */
	const int pcf_unit = r->is_frag ? shadow_unit(b->addr, r->hash) : -1, pcf = pcf_unit >= 0 && shadow_filter_want() ? 16 : 0;
	ShaderEntry *e = shader_find(r->hash, r->hash2, r->kind, r->cube_mask, r->snap_mask, layout_hash, pcf, r->points, r->fzero);
	if (e) rc.have++;
	else if ((e = shader_new(b->addr, prog, r->hash, r->hash2, vl, fl, sa, r->kind, r->cube_mask, r->snap_mask, r->has_vf ? &r->vf : 0, layout_hash, pcf_unit, pcf, r->points, r->fzero, 1))) rc.built_sh++;
	if (!e || (!shader_pending(e) && !e->ok)) { r->state = 2; rc.skipped++; return; }
	if (!e->rid) e->rid = r->id;
	r->e = e; r->state = 1;
	for (int k = r->pipes; k; k = rc.l[k - 1].next) recipe_try_pipe(rc.l[k - 1].pipe);
}
/* ---- the warm-up: every recipe built once from the game's own files (gxp_index.c) and released, so that the OS's shader
 * cache holds it before the game first loads its programs -- a level's registration then builds at warm speed (Killzone's
 * level 1: ~950 builds in 0.4 s warm against ~7 s cold, on a load screen of 1-2 s). Nothing stays built: memory doesn't grow
 * with the number of levels the recipes cover. What it built is remembered (warm.txt in the shader cache: a key per shader
 * module and per pipeline), but every start builds them all again (warm_open: the OS's cache is shared and size-limited,
 * and lets builds go): a few seconds of the workers at OS-cache speed. RECOMP_SHADER_LOADER=0: off. */
#define WARM_HEADER "# ativ warm 1"
#define WARM_SCRATCH (1u << 20)
static const char *shader_cache_dir(void) { const char *e = getenv("RECOMP_SHADER_CACHE"); return e ? (*e && strcmp(e, "0") ? e : 0) : "shader_cache"; }
static void warm_fingerprint(char *out, size_t n) {
#ifdef _WIN32
	const char *rel = "windows";
#else
	struct utsname u; const char *rel = uname(&u) ? "?" : u.release;   /* (an OS update clears its shader cache) */
#endif
#ifdef RECOMP_SPIRV_CROSS
	snprintf(out, n, "%s %s %s", WARM_HEADER, MSL_CACHE_MAGIC, rel);
#else
	snprintf(out, n, "%s spirv %s", WARM_HEADER, rel);
#endif
}
static void warm_open(const char *dir) {   /* warm.txt: what earlier starts built (into rc_set), and the file open for this one's */
	char path[1100], fp[160], line[256]; snprintf(path, sizeof path, "%s/warm.txt", dir); warm_fingerprint(fp, sizeof fp);
	FILE *f = fopen(path, "r"); int same = 0, n = 0;
	if (f) {
		same = fgets(line, sizeof line, f) && !strncmp(line, fp, strlen(fp)) && line[strlen(fp)] == '\n';
		unsigned long long k; char t;
		/* counted, no longer trusted (2026-10-25): the OS's shader cache is shared by every program and size-limited (macOS:
		 * ~0.5 GB of rotating files), so builds a start made can be gone by the next -- a night of GPU test runs pushed out a
		 * Killzone level's, the warm-up skipped 8031 builds as warm, and ~270 shaders compiled cold mid-play (70-85 ms each).
		 * Every start builds every recipe again: at OS-cache speed when it still has them (well under a millisecond each), at
		 * boot rather than mid-play when it doesn't */
		while (same && fgets(line, sizeof line, f)) if (sscanf(line, "%c %16llx", &t, &k) == 2 && (t == 's' || t == 'p')) n++;
		fclose(f);
	}
	snprintf(rc.all_fp, sizeof rc.all_fp, "%s vc217-all1 %s", fp, vk_device_name[0] ? vk_device_name : "?");
	{ char mp[1100]; snprintf(mp, sizeof mp, "%s/all_shaders_vc217.done", dir);
	  FILE *mf = fopen(mp, "r"); rc.all_marker_ok = 0; rc.all_marker_count = 0;
	  if (mf) { char ml[600]; int mc = 0;
		if (fgets(ml, sizeof ml, mf) && !strncmp(ml, rc.all_fp, strlen(rc.all_fp)) && ml[strlen(rc.all_fp)] == '\n'
		    && fgets(ml, sizeof ml, mf) && sscanf(ml, "programs %d", &mc) == 1 && mc > 0) {
			rc.all_marker_ok = 1; rc.all_marker_count = mc; }
		fclose(mf); } }
	rc.warm_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);   /* (this start's builds, written afresh) */
	if (rc.warm_fd >= 0) { char h[200]; const int k = snprintf(h, sizeof h, "%s\n", fp); if (write(rc.warm_fd, h, (size_t)k) != k) { close(rc.warm_fd); rc.warm_fd = -1; } }
	if (rc.warm_fd >= 0) __atomic_store_n(&warm_record, 1, __ATOMIC_RELAXED);
	if (n) fprintf(stderr, "    gpu: shader recipes: %d builds made last start (%s): all made again, the OS's cache may have let some go\n", n, path);
}
static void warm_drain(void) {   /* the warm-up builds the workers finished: into warm.txt, and their objects released */
	pthread_mutex_lock(&warm_m);
	struct WarmDone *d = warm_dones; const int nd = nwarm_dones; struct WarmRel *r = warm_rels; const int nr = nwarm_rels;
	warm_dones = 0; nwarm_dones = warm_dones_cap = 0; warm_rels = 0; nwarm_rels = warm_rels_cap = 0;
	pthread_mutex_unlock(&warm_m);
	for (int i = 0; i < nd; i++) {
		if (!rc_set_add(d[i].key ^ (d[i].kind == 's' ? WTAG_S : WTAG_P)) || rc.warm_fd < 0) continue;
		char l[48]; const int k = snprintf(l, sizeof l, "%c %016llx\n", d[i].kind, (unsigned long long)d[i].key);
		if (write(rc.warm_fd, l, (size_t)k) != k) { close(rc.warm_fd); rc.warm_fd = -1; }
	}
	for (int i = 0; i < nr; i++) {
		if (r[i].pipe) SDL_ReleaseGPUGraphicsPipeline(gpu(), r[i].pipe);
		if (r[i].e) { if (r[i].e->shader) SDL_ReleaseGPUShader(gpu(), r[i].e->shader); free(r[i].e); }
	}
	free(d); free(r);
}
static int warm_scratch(void) {   /* guest memory the warm-up decodes programs in (usse_decode_uncached reads guest addresses) */
	if (!rc.scratch[1]) { extern uint32_t guest_alloc(uint32_t size, uint32_t align); rc.scratch[0] = guest_alloc(WARM_SCRATCH, 64); rc.scratch[1] = rc.scratch[0] ? guest_alloc(WARM_SCRATCH, 64) : 0; }
	return rc.scratch[1] != 0;
}
static int warm_translate(int i, ShaderEntry *e, ShaderJob *sj) {   /* recipe i translated from the game's files: 1, 0 failed, -1 its programs aren't there */
	const Recipe *r = &rc.r[i]; uint32_t sz, sz2 = 0;
	const uint8_t *b = gxp_index_program(r->hash, &sz), *b2 = r->is_frag && r->hash2 ? gxp_index_program(r->hash2, &sz2) : 0;
	if (!b || (r->is_frag && r->hash2 && !b2) || sz > WARM_SCRATCH || sz2 > WARM_SCRATCH || !warm_scratch()) return -1;
	memcpy(G(rc.scratch[0]), b, sz < 128 ? 128 : sz); if (b2) memcpy(G(rc.scratch[1]), b2, sz2 < 128 ? 128 : sz2);   /* (gxp_index keeps at least the 128 bytes the hash reads) */
	UsseProgram *prog = usse_decode_uncached(rc.scratch[0]), *vprog = b2 ? usse_decode_uncached(rc.scratch[1]) : 0;
	int ok = prog && usse_program_hash(prog) == r->hash && (!b2 || (vprog && usse_program_hash(vprog) == r->hash2));
	if (ok) {
		memset(e, 0, sizeof *e);
		e->addr = rc.scratch[0]; e->hash = r->hash; e->hash2 = r->hash2; e->kind = r->kind; e->cube_mask = r->cube_mask; e->snap_mask = r->snap_mask;
		e->layout_hash = r->has_vf ? hash32(&r->vf, sizeof r->vf) | 1 : 0; e->points = r->points; e->fzero = r->fzero; e->prebuilt = 1;   /* (prebuilt: no hitch log) */
		e->pcf_unit = r->is_frag ? shadow_unit(rc.scratch[0], r->hash) : -1; e->pcf = e->pcf_unit >= 0 && shadow_filter_want() ? 16 : 0;
		uint32_t sa[256]; memset(sa, 0, sizeof sa); for (int k = 0; k < r->nsa; k++) sa[r->sa_idx[k]] = r->sa_unit[k];
		const UsseFragLayout *fl = r->is_frag ? usse_fragment_layout(prog) : 0;
		usse_spirv_key(prog, fl, sa, &e->kind, &e->cube_mask, &e->snap_mask);   /* (get_shader's key) */
		ok = shader_translate(e, prog, r->is_frag ? (vprog ? usse_vertex_layout(vprog) : 0) : usse_vertex_layout(prog), fl, sa, r->has_vf ? &r->vf : 0, sj);
	}
	usse_program_free(prog); usse_program_free(vprog);
	return ok;
}
static uint64_t warm_shader_key(const ShaderJob *sj) { return sj->e->wkey; }   /* (shader_translate's) */
static uint64_t warm_pipe_key(const PipeRecipe *q) { return pipe_warm_key(rc.r[q->vs].wkey, rc.r[q->fs].wkey, q->v); }
static void warm_hold_done(Recipe *r) { if (r->wheld) { r->wheld = 0; warm_unref(r->we); } }   /* the warm-up has made every pipeline it will with r's shader */
static void warm_pipe(PipeRecipe *q) {   /* a pipeline of two warm-up shaders, built and released */
	Recipe *a = &rc.r[q->vs], *b = &rc.r[q->fs];
	q->wdone = 1;
	GfxDraw d; draw_of_state(q->v, &d);
	int null_fs = q->v[6] && null_fs_on() && null_fragment_shader() != 0;
	SDL_GPUGraphicsPipelineCreateInfo ci; SDL_GPUColorTargetDescription ctd;
	PipeEntry *p = calloc(1, sizeof *p);
	if (p) {   /* (its references to the shaders first: the warm-up's own may be the last ones, let go of below) */
		pipe_create_info(&d, a->we, b->we, q->v[2], q->v[3], q->v[4], q->v[5], q->v[1], &null_fs, &ci, &ctd);
		p->pending = 1; p->prebuilt = 1;
		__atomic_add_fetch(&a->we->wrefs, 1, __ATOMIC_ACQ_REL); if (!null_fs) __atomic_add_fetch(&b->we->wrefs, 1, __ATOMIC_ACQ_REL);
		BuildJob bj = { .is_pipe = 1, .low = 2, .pj = { p, ci, ctd, a->hash, b->hash, us_now(), 0, a->we, null_fs ? 0 : b->we, null_fs, 1, q->wkey } };
		if (!build_enqueue(&bj)) pipeline_build(&bj.pj);
		rc.w_pp++;
	}
	if (--a->wleft == 0) warm_hold_done(a);
	if (b != a && --b->wleft == 0) warm_hold_done(b);
}
static void recipes_warm_slice(uint64_t t0, uint64_t budget);
static void prep_first_all_confirm(void);   /* vc217: index ready, marker vs program count (below) */
static void recipes_warm(uint64_t t0, uint64_t budget) {   /* (recipes_step, when no registration is being handled) a slice of the warm-up */
	if (rc.warm_phase == 1) { if (!gxp_index_ready()) return; rc.warm_phase = 2; rc.warm_at = 0; rc.warm_t0 = rc_us(); prep_first_all_confirm(); }
	recipes_warm_slice(t0, budget);
	rc.t_warm += rc_us() - t0;
}
static int pst_group(const int32_t *v, const int32_t *w) {   /* the same (blend, depth/stencil) state: what NVIDIA's fragment stage depends on (pipe_state: 2 has_depth, 4-5, 7-14 depth/stencil, 16-23 blend) */
	if (v[2] != w[2] || v[4] != w[4] || v[5] != w[5]) return 0;
	for (int k = 7; k <= 14; k++) if (v[k] != w[k]) return 0;
	for (int k = 16; k <= 23; k++) if (v[k] != w[k]) return 0;
	return 1;
}
static int pred_states_want(void) {
#ifdef __ANDROID__
	int want = shader_predict_states_default(1);   /* vc217: 3 states on Android, workers shared with the game */
#else
	int want = shader_predict_states_default(0);
#endif
	const char *n = getenv("RECOMP_PIPE_PREDICT_N"); if (n && atoi(n) > 0) want = atoi(n) < 8 ? atoi(n) : 8;
	return want;
}
static void pred_states(void) {   /* predicted pipelines' states: RECOMP_PIPE_PREDICT_STATES=<file> (a pipe_state record a line, or whole P lines), else the recipes' most common (blend, depth/stencil) states */
	rc.npst = 0;
	int want = pred_states_want();
	const char *path = getenv("RECOMP_PIPE_PREDICT_STATES");
	FILE *f = path && *path ? fopen(path, "r") : 0;
	if (f) {
		char line[1024];
		while (rc.npst < want && fgets(line, sizeof line, f)) {
			char *q = line; if (*q == 'P') for (int skip = 0; skip < 3 && *q; skip++) { while (*q && *q != ' ') q++; while (*q == ' ') q++; }   /* (a P line: its ids skipped) */
			int32_t v[NPV]; int k = 0; char *end;
			for (; k < NPV; k++) { long x = strtol(q, &end, 10); if (end == q) break; v[k] = (int32_t)x; q = end; }
			if (k == NPV) memcpy(rc.pst[rc.npst++], v, sizeof v);
		}
		fclose(f);
		return;
	}
	enum { G = 128 }; static struct { int32_t v[NPV]; int n; } g[G]; int ng = 0;   /* (the groups, each with its first record as its state) */
	for (int i = 0; i < rc.np; i++) {
		const int32_t *v = rc.p[i].v;
		if (v[6] || v[15]) continue;   /* (no fragment shader of its own: the null one, or the program disabled) */
		int k = 0; while (k < ng && !pst_group(g[k].v, v)) k++;
		if (k == ng) { if (ng == G) continue; memcpy(g[ng].v, v, sizeof g[ng].v); g[ng].n = 0; ng++; }
		g[k].n++;
	}
	if (!ng) {   /* vc217 first install: no recipes yet, so synthesize the common states or predicted pipelines never compile */
		static const int32_t fb[3][26] = {
			{ 0,0,1,TK_U8,1,1,0, 1,1, 7,0,0,0, 255,255,0, 0,15,0,0,1,0,1,0, 0,0 },          /* opaque, depth write, LESS */
			{ 0,0,1,TK_U8,1,1,0, 0,3, 7,0,0,0, 255,255,0, 1,15,1,1,4,5,1,5, 0,0 },          /* alpha blend, no depth write, LEQUAL */
			{ 0,0,0,TK_U8,0,0,0, 0,7, 7,0,0,0, 255,255,0, 0,15,0,0,1,0,1,0, 0,0 } };        /* no depth (UI) */
		for (int n = 0; n < want && n < 3; n++) memcpy(rc.pst[rc.npst++], fb[n], sizeof fb[n]);
		fprintf(stderr, "    gpu: shader predict vc217: no recipes yet: %d synthesized pipeline states\n", rc.npst);
		return;
	}
	for (int n = 0; n < want && n < ng; n++) {   /* (the largest groups, in order) */
		int best = -1; for (int k = 0; k < ng; k++) if (g[k].n > 0 && (best < 0 || g[k].n > g[best].n)) best = k;
		if (best < 0) break;
		memcpy(rc.pst[rc.npst++], g[best].v, sizeof g[best].v); g[best].n = -1;
	}
}
static ShaderEntry *stand_in_vs(void) {   /* a vertex shader for predicted pipelines: the first program in the files that translates (its PA-record variant), built once and held */
	for (int i = 0; i < gxp_index_count(); i++) {
		uint32_t h = gxp_index_hash_at(i), sz; const uint8_t *b = gxp_index_program(h, &sz);
		if (!b || sz > WARM_SCRATCH || !warm_scratch()) continue;
		memcpy(G(rc.scratch[1]), b, sz < 128 ? 128 : sz);
		UsseProgram *prog = usse_decode_uncached(rc.scratch[1]);
		if (!prog || usse_program_hash(prog) != h || usse_is_fragment(prog)) { usse_program_free(prog); continue; }
		UsseDraw d; memset(&d, 0, sizeof d); usse_setup_registers(prog, &d, 0, 0);
		uint32_t sa[256]; for (int k = 0; k < 256; k++) sa[k] = d.sa_unit[k] ? d.sa_unit[k] - 1u : d.sa[k].u;
		ShaderEntry *e = calloc(1, sizeof *e); ShaderJob sj;
		if (!e) { usse_program_free(prog); return 0; }
		e->addr = rc.scratch[1]; e->hash = h; e->kind = -1; e->pcf_unit = -1; e->prebuilt = 1;
		const int ok = shader_translate(e, prog, usse_vertex_layout(prog), 0, sa, 0, &sj);
		usse_program_free(prog);
		if (!ok || e->nldst) { if (ok) usse_spirv_free(&sj.m); free(e); continue; }   /* (no LDST windows: nothing for them to point at) */
		e->warm = 1; e->wrefs = 2; e->pred = 1;   /* (its build's reference and the pass's, let go of when the pass is done) */
		shader_enqueue(&sj, 2);
		return e;
	}
	return 0;
}
static ShaderEntry *stand_in_fs(void) {   /* vc217: a fragment shader for predicted vertex pipelines (stand_in_vs's mirror) */
	for (int i = 0; i < gxp_index_count(); i++) {
		uint32_t h = gxp_index_hash_at(i), sz; const uint8_t *b = gxp_index_program(h, &sz);
		if (!b || sz > WARM_SCRATCH || !warm_scratch()) continue;
		memcpy(G(rc.scratch[1]), b, sz < 128 ? 128 : sz);
		UsseProgram *prog = usse_decode_uncached(rc.scratch[1]);
		if (!prog || usse_program_hash(prog) != h || !usse_is_fragment(prog)) { usse_program_free(prog); continue; }
		const UsseFragLayout *fl = usse_fragment_layout(prog);
		UsseDraw d; memset(&d, 0, sizeof d); usse_setup_registers(prog, &d, 0, 0);
		uint32_t sa[256]; for (int k = 0; k < 256; k++) sa[k] = d.sa_unit[k] ? d.sa_unit[k] - 1u : d.sa[k].u;
		int kind = TK_U8; uint32_t cube = usse_spirv_predict_cube(prog, fl, sa); usse_spirv_key(prog, fl, sa, &kind, &cube, 0);
		ShaderEntry *e = calloc(1, sizeof *e); ShaderJob sj;
		if (!e) { usse_program_free(prog); return 0; }
		e->addr = rc.scratch[1]; e->hash = h; e->kind = kind; e->cube_mask = cube; e->prebuilt = 1;
		e->pcf_unit = shadow_unit(rc.scratch[1], h); e->pcf = e->pcf_unit >= 0 && shadow_filter_want() ? 16 : 0;
		const int ok = shader_translate(e, prog, 0, fl, sa, 0, &sj);
		usse_program_free(prog);
		if (!ok) { free(e); continue; }
		e->warm = 1; e->wrefs = 2; e->pred = 1;
		shader_enqueue(&sj, 2);
		return e;
	}
	return 0;
}
static void predict_pipe(ShaderEntry *vs, ShaderEntry *fs, const int32_t v[NPV]) {   /* a predicted pipeline built and released (warm_pipe's), unless warm already */
	const uint64_t key = pipe_warm_key(vs->wkey, fs->wkey, v);
	if (*rc_slot(key ^ WTAG_P)) { rc.p_pp_warm++; prep_account(1); return; }
	GfxDraw d; draw_of_state(v, &d);
	int null_fs = 0; SDL_GPUGraphicsPipelineCreateInfo ci; SDL_GPUColorTargetDescription ctd;
	PipeEntry *p = calloc(1, sizeof *p); if (!p) return;
	pipe_create_info(&d, vs, fs, v[2], v[3], v[4], v[5], v[1], &null_fs, &ci, &ctd);
	p->pending = 1; p->prebuilt = 1;
	__atomic_add_fetch(&vs->wrefs, 1, __ATOMIC_ACQ_REL); __atomic_add_fetch(&fs->wrefs, 1, __ATOMIC_ACQ_REL);
	BuildJob bj = { .is_pipe = 1, .low = 2, .pj = { p, ci, ctd, vs->hash, fs->hash, us_now(), 0, vs, fs, 0, 1, key } };
	if (!build_enqueue(&bj)) pipeline_build(&bj.pj);
	rc.p_pp++;
}
static void predict_warm(uint32_t hash) {   /* a program in the game's files: predicted shader+pipelines built and released, unless warm already */
	uint32_t sz; const uint8_t *b = gxp_index_program(hash, &sz);
	if (!b || sz > WARM_SCRATCH || !warm_scratch()) { rc.p_fail++; prep_account(1 + rc.npst); return; }
	memcpy(G(rc.scratch[0]), b, sz < 128 ? 128 : sz);
	UsseProgram *prog = usse_decode_uncached(rc.scratch[0]);
	if (!prog || usse_program_hash(prog) != hash) { usse_program_free(prog); rc.p_fail++; prep_account(1 + rc.npst); return; }
	if (!usse_is_fragment(prog)) {   /* vc217 vertex: PA-record variant + 1 predicted pipeline (fetch-plan variants stay the draw's) */
		UsseDraw vd; memset(&vd, 0, sizeof vd); usse_setup_registers(prog, &vd, 0, 0);
		uint32_t vsa[256]; for (int k = 0; k < 256; k++) vsa[k] = vd.sa_unit[k] ? vd.sa_unit[k] - 1u : vd.sa[k].u;
		ShaderEntry *e = calloc(1, sizeof *e); ShaderJob sj;
		if (!e) { usse_program_free(prog); prep_account(1 + rc.npst); return; }
		e->addr = rc.scratch[0]; e->hash = hash; e->kind = -1; e->pcf_unit = -1; e->prebuilt = 1;
		const int ok = shader_translate(e, prog, usse_vertex_layout(prog), 0, vsa, 0, &sj);
		usse_program_free(prog);
		if (!ok) { free(e); rc.p_fail++; prep_account(1 + rc.npst); return; }
		const int warm = *rc_slot(e->wkey ^ WTAG_S) != 0;
		const int pipe_need = rc.stand_fs && rc.npst && !*rc_slot(pipe_warm_key(e->wkey, rc.stand_fs->wkey, rc.pst[0]) ^ WTAG_P);
		if (warm && !pipe_need) { usse_spirv_free(&sj.m); free(e); rc.p_vert_warm++; prep_account(1 + rc.npst); return; }
		e->warm = 1; e->wrefs = 2; e->pred = 1;
		if (warm) { rc.p_vert_warm++; prep_account(1); } else rc.p_vert++;
		prep_account(rc.npst > 0 ? rc.npst - 1 : 0);   /* one pipeline state only: the rest of the card's slots are accounted */
		if (!rc.stand_fs || !rc.npst) prep_account(1);
		shader_enqueue(&sj, 2);
		if (rc.stand_fs && rc.npst) predict_pipe(e, rc.stand_fs, rc.pst[0]);
		warm_unref(e);
		return;
	}
	if (rc_prog(hash, 0)) { rc.p_recorded++; prep_account(1 + rc.npst); usse_program_free(prog); return; }   /* fragment recipe: built as recorded */
	rc.p_frag++;
	const UsseFragLayout *fl = usse_fragment_layout(prog);
	UsseDraw d; memset(&d, 0, sizeof d); usse_setup_registers(prog, &d, 0, 0);   /* (its literals and dependent-sampler table: no uniform buffers) */
	uint32_t sa[256]; for (int i = 0; i < 256; i++) sa[i] = d.sa_unit[i] ? d.sa_unit[i] - 1u : d.sa[i].u;   /* (gfx_gpu_draw's sa_for_smp) */
	const uint32_t cube = usse_spirv_predict_cube(prog, fl, sa);
	const int kinds[] = {TK_U8, TK_F16, TK_F32, TK_F16RAW};
	for (unsigned k = 0; k < sizeof kinds / sizeof kinds[0]; k++) {   /* raw-word colour variants that usse_spirv_key keeps */
		int kind = kinds[k]; uint32_t c = cube; usse_spirv_key(prog, fl, sa, &kind, &c, 0);
		if (kind != kinds[k]) continue;
		ShaderEntry *e = calloc(1, sizeof *e); ShaderJob sj;
		if (!e) break;
		e->addr = rc.scratch[0]; e->hash = hash; e->kind = kind; e->cube_mask = c; e->prebuilt = 1;   /* (prebuilt: no hitch log) */
		e->pcf_unit = shadow_unit(rc.scratch[0], hash); e->pcf = e->pcf_unit >= 0 && shadow_filter_want() ? 16 : 0;
		if (!shader_translate(e, prog, 0, fl, sa, 0, &sj)) { free(e); rc.p_fail++; prep_account(1 + rc.npst); continue; }
		const int warm = *rc_slot(e->wkey ^ WTAG_S) != 0;
		int need = !warm;   /* (or one of its predicted pipelines isn't warm) */
		for (int st = 0; !need && rc.stand_vs && st < rc.npst; st++) need = !*rc_slot(pipe_warm_key(rc.stand_vs->wkey, e->wkey, rc.pst[st]) ^ WTAG_P);
		if (!need) { usse_spirv_free(&sj.m); free(e); rc.p_warm++; rc.p_pp_warm += rc.stand_vs ? rc.npst : 0; prep_account(1 + rc.npst); continue; }
		e->warm = 1; e->wrefs = 2; e->pred = 1;   /* (references: its build's, and this pass's while it queues pipelines; pred: no MSL file) */
		if (warm) { rc.p_warm++; prep_account(1); } else rc.p_sh++;
		if (!rc.stand_vs) prep_account(rc.npst);   /* no stand-in vertex: no predicted pipelines to build */
		shader_enqueue(&sj, 2);   /* (warm already but with pipelines to make: the module again -- on Vulkan it costs nothing) */
		for (int st = 0; rc.stand_vs && st < rc.npst; st++) predict_pipe(rc.stand_vs, e, rc.pst[st]);
		warm_unref(e);
	}
	usse_program_free(prog);
}
/* a program the game registered that no recipe names (a level nobody recorded: Killzone's multiplayer maps were 2-50%
 * covered by the shipped recipes): a fragment program's predicted shader goes into the table now, as a recipe's would, on
 * the level's load screen -- not when the predicted pass reaches it in the files' order (on a machine that never compiled
 * them, a quarter of an hour on two workers), and with its MSL kept like any table shader's. Vertex programs wait for
 * their draws: a vertex shader's fetch plan is the draw's vertex formats */
static void predict_registered(uint32_t addr, uint32_t h) {
	uint32_t size;
	if (nshaders >= MAXSHADER * 3 / 4 || memcmp(G(addr), "GXP", 4) || usse_content_hash(addr, &size) != h) return;   /* (unregistered since, its memory reused) */
	const UsseProgram *prog = usse_get(addr);
	if (!prog || !usse_is_fragment(prog)) return;
	const uint32_t hash = usse_program_hash(prog);
	const UsseFragLayout *fl = usse_fragment_layout(prog);
	UsseDraw d; memset(&d, 0, sizeof d); usse_setup_registers(prog, &d, 0, 0);   /* (predict_warm's prediction) */
	uint32_t sa[256]; for (int i = 0; i < 256; i++) sa[i] = d.sa_unit[i] ? d.sa_unit[i] - 1u : d.sa[i].u;
	const uint32_t cube = usse_spirv_predict_cube(prog, fl, sa);
	const int pcf_unit = shadow_unit(addr, hash), pcf = pcf_unit >= 0 && shadow_filter_want() ? 16 : 0;
	for (int k = 0; k < 3; k++) {
		int kind = k; uint32_t c = cube; usse_spirv_key(prog, fl, sa, &kind, &c, 0);
		if (kind != k) break;
		if (shader_find(hash, 0, kind, c, 0, 0, pcf, 0, 0)) { rc.have++; continue; }
		if (shader_new(addr, prog, hash, 0, 0, fl, sa, kind, c, 0, 0, 0, pcf_unit, pcf, 0, 0, 1)) rc.built_pred++;
		if (recipes_verify()) fprintf(stderr, "    gpu: shader recipes: frame %llu: predicted at registration: fragment shader %#x (%08x) kind %d cube %x pcf %d\n", (unsigned long long)gpu_frame_no, addr, hash, kind, c, pcf);
	}
}
static int pred_low_cap = -1;   /* the bulk lane's cap before the predicted pass lowered it (-1: not lowered) */
static void pred_throttle(int on) {   /* the predicted pass builds on at most RECOMP_SHADER_PREDICT_WORKERS (default 2) workers: a cold first
                                       * session's own builds queue behind whatever the OS's shader compiler already has (Killzone, every
                                       * shader cold: draws waited 9-17 s with the pass on 6 workers against 4.4 s without it) */
	pthread_mutex_lock(&bq_m);
	if (on && pred_low_cap < 0) { static int n = -1; if (n < 0) { const char *e = getenv("RECOMP_SHADER_PREDICT_WORKERS"); n = e && atoi(e) > 0 ? atoi(e) : 2; }
		pred_low_cap = bq_bulk_cap; bq_bulk_cap = n; }   /* (the bulk lane only: a level's own prebuilds, bq_head[2], keep every low worker) */
	else if (!on && pred_low_cap >= 0) { bq_bulk_cap = pred_low_cap; pred_low_cap = -1; pthread_cond_broadcast(&bq_c); }
	pthread_mutex_unlock(&bq_m);
}
static void warm_archive(void) {   /* the recipes' warm-up is done (what follows, the predicted shaders, isn't archived): this machine's archive written (mtl_archive.m) */
#ifdef RECOMP_MTL_ARCHIVE
	if (!mtl_archive_on) return;
	fprintf(stderr, "    gpu: shader archive: so far %u shaders and %u view variants made from their kept libraries\n", __atomic_load_n(&n_shader_libs, __ATOMIC_RELAXED), __atomic_load_n(&n_view_libs, __ATOMIC_RELAXED));
	mtl_archive_report();
	mtl_archive_flush_soon(1);
#endif
}
void gfx_gpu_quit(void) {   /* the window closes (window.c: _exit, no atexit handlers): this machine's archive written first */
#ifdef RECOMP_MTL_ARCHIVE
	if (mtl_archive_on) mtl_archive_flush(2);
#endif
}
/* ---- the shader prep card (overlay.cpp build_prep). A first start's warm-up of every recipe can take minutes (cold,
 * on an M4 Pro: Killzone's ~5.6k shaders and ~9.6k pipelines in 142 s, Uncharted's 254 builds in 5 s), and a draw whose shader
 * isn't built yet waits for it or is skipped. Once the warm-up's builds have run 1.5 s from the first one done (8 s at
 * most), the time left is estimated from their rate: over RECOMP_SHADER_PREP_SECS (15) the overlay pauses the game under a card with
 * the progress and Skip, and every build worker takes the warm-up (no reserve for draws: the game is paused). The
 * paused game doesn't present, so the window's loop steps the warm-up instead (gfx_gpu_shader_prep_tick: any pause,
 * the menu's too). Later starts find the OS's shader cache warm and finish under the limit: no card. An update's new
 * recipes, or an OS update that cleared the cache, bring it back for what's missing. Settings "shader_prep" 0: never;
 * RECOMP_SHADER_PREP=0 never, =1 always (the card's own test). vc217 first play (Nelliel): the card goes up at once and
 * stays through the recipes AND the predicted pass over every program in the game files (fragment predicted variants,
 * vertex PA variants, their pipelines), so all shaders compile before play; a marker in the shader cache
 * (all_shaders_vc217.done, fingerprint + program count) makes it first-time only. Skip still finishes behind the game
 * and only then writes the marker. Later starts: predicted builds behind the game as before. */
static int prep_total, prep_reserve = -1, prep_said; static uint64_t prep_t0, prep_first, prep_rate_t; static uint32_t prep_rate_n; static double prep_rate;
static int prep_force(void) { static int v = -2; if (v == -2) { const char *e = getenv("RECOMP_SHADER_PREP"); v = e && *e ? atoi(e) : -1; } return v; }
static void prep_workers(int all) {   /* the card up: every worker on the warm-up; down: the reserve for draws back */
	pthread_mutex_lock(&bq_m);
	if (all && prep_reserve < 0) { prep_reserve = bq_low_cap; bq_low_cap = bq_workers; pthread_cond_broadcast(&bq_c); }
	else if (!all && prep_reserve >= 0) { bq_low_cap = prep_reserve; prep_reserve = -1; }
	pthread_mutex_unlock(&bq_m);
}
static void prep_maybe_first_all(void) {   /* recipes_load: provisional card before the index scan finishes */
	extern int window_active(void); extern int settings_int(const char *, int);
	const int f = prep_force();
	const int prep_on = f == 1 || (f >= 0 && settings_int("shader_prep", 1));
	if (!shader_first_all_needed(prep_on, predict_on(), 1, rc.all_marker_ok) || !window_active() || !gpu_async()) return;
	prep_first_all = 1;
	prep_total = shader_first_all_total(rc.nr, rc.np, 325, pred_states_want());   /* provisional until the index is ready */
	prep_t0 = prep_rate_t = rc_us(); prep_first = 0; prep_rate_n = 0; prep_rate = 0;
	__atomic_store_n(&prep_built, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&prep_state, PREP_CARD, __ATOMIC_RELEASE);
	fprintf(stderr, "    gpu: shader prep vc217: first play: compiling all shaders before play (recipes %d/%d + every program in the game files), Skip builds behind the game\n", rc.nr, rc.np);
}
static void prep_first_all_confirm(void) {   /* index ready: the marker covers these programs, or the card stays */
	if (!prep_first_all) return;
	const int count = gxp_index_count();
	if (rc.all_marker_ok && rc.all_marker_count >= count) {
		prep_first_all = 0;
		__atomic_store_n(&prep_state, PREP_OFF, __ATOMIC_RELEASE);
		fprintf(stderr, "    gpu: shader prep vc217: marker covers %d programs: no first-all card\n", count);
		return;
	}
	prep_total = shader_first_all_total(rc.nr, rc.np, count, pred_states_want());
	fprintf(stderr, "    gpu: shader prep vc217: %d programs in the game files: card total %d\n", count, prep_total);
}
static void prep_first_all_marker(void) {   /* predicted pass fully done: first-time is over (atomic tmp+rename) */
	const char *dir = shader_cache_dir(); if (!dir) return;
	char tmp[1100], dst[1100];
	snprintf(tmp, sizeof tmp, "%s/all_shaders_vc217.done.tmp", dir);
	snprintf(dst, sizeof dst, "%s/all_shaders_vc217.done", dir);
	FILE *f = fopen(tmp, "w"); if (!f) return;
	fprintf(f, "%s\nprograms %d\nfragment %d vertex %d pipelines %d fail %d\n", rc.all_fp, gxp_index_count(), rc.p_frag, rc.p_vert, rc.p_pp, rc.p_fail);
	if (!fclose(f) && !rename(tmp, dst))
		fprintf(stderr, "    gpu: shader prep vc217: all shaders compiled, marker written (%d programs)\n", gxp_index_count());
	else remove(tmp);
}
/* Senran v109 shader prewarm cap: on <=4.5 GB devices (T612/G85 class) the
 * warm-up queue is capped harder so entry prewarm cannot spike RAM beside
 * the game; builds still complete, new shaders still add asynchronously
 * during play and are recorded into the persistent recipes/pipeline cache
 * for the next start. RECOMP_SHADER_PREWARM_QUEUE overrides. */
static int prewarm_queue_cap(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("RECOMP_SHADER_PREWARM_QUEUE");
		if (e && *e) v = atoi(e);
		else {
			long mem_kb = 0; FILE *f = fopen("/proc/meminfo", "r");
			if (f) { char line[128]; while (fgets(line, sizeof line, f)) if (sscanf(line, "MemTotal: %ld kB", &mem_kb) == 1) break; fclose(f); }
			v = mem_kb && mem_kb <= 4500000L ? 16 : 48;
			fprintf(stderr, "    gpu: shader prewarm v109: queue cap %d (MemTotal %ld kB%s), persistent recipes + pipeline cache, async-add on\n",
			        v, mem_kb, v == 16 ? ", 4 GB cap" : "");
		}
		if (v < 4) v = 4; if (v > 256) v = 256;
	}
	return v;
}
static void prep_start(void) {   /* the warm-up's builds begin: rc.w_need_sh shaders and rc.w_need_pp pipelines */
	extern int window_active(void); extern int settings_int(const char *, int);
	if (prep_first_all) {   /* card already up: exact total, progress kept */
		prep_total = (int)__atomic_load_n(&prep_built, __ATOMIC_RELAXED)
			+ shader_first_all_total(rc.w_need_sh, rc.w_need_pp, gxp_index_count(), pred_states_want());
		if (__atomic_load_n(&prep_state, __ATOMIC_ACQUIRE) == PREP_CARD) prep_workers(1);
		return;
	}
	prep_total = rc.w_need_sh + rc.w_need_pp; prep_t0 = prep_rate_t = rc_us(); prep_first = 0; prep_rate_n = 0; prep_rate = 0;
	__atomic_store_n(&prep_built, 0, __ATOMIC_RELAXED);
	const int f = prep_force();
	prep_state = f == 0 || !window_active() || bq_workers <= 0 || !gpu_async() || (f < 0 && !settings_int("shader_prep", 1)) ? PREP_OFF : PREP_MEASURE;
}
static void prep_finish(void) {   /* the recipes' builds are all done */
	if (prep_state == PREP_OFF || prep_state == PREP_FINISHED) return;
	if (prep_state != PREP_QUIET) fprintf(stderr, "    gpu: shader prep: %d builds in %.1f s%s\n", prep_total, (rc_us() - prep_t0) / 1e6, prep_state == PREP_BACKGROUND ? " (skipped: built behind the game)" : "");
	__atomic_store_n(&prep_state, prep_state == PREP_QUIET ? PREP_OFF : PREP_FINISHED, __ATOMIC_RELEASE);
	prep_workers(0);
}
static void prep_update(void) {   /* each warm-up step: the rate, and whether to ask for the card */
	if (prep_state != PREP_MEASURE && prep_state != PREP_CARD && prep_state != PREP_BACKGROUND) return;
	const uint64_t now = rc_us(); const uint32_t b = __atomic_load_n(&prep_built, __ATOMIC_RELAXED);
	if (now - prep_rate_t >= 1000000) {   /* (the rate over the last second or so, smoothed: the card's speed, not the measuring's) */
		const double r = (b - prep_rate_n) / ((now - prep_rate_t) / 1e6); prep_rate = prep_rate > 0 ? prep_rate * 0.7 + r * 0.3 : r; prep_rate_t = now; prep_rate_n = b;
	}
	if (prep_state != PREP_MEASURE) return;
	if (b && !prep_first) { prep_first = now; prep_rate_t = now; prep_rate_n = b; }
	/* the rate from the first build done, not from the start: the first cold compiles take a while to come back (Uncharted's
	 * cold start: none done at 2 s, all 268 at 5.2 s), and counted from the start they made a 5 s warm-up look endless */
	const double el = (now - prep_t0) / 1e6, run = prep_first ? (now - prep_first) / 1e6 : 0;
	if (prep_force() == 1 ? el < 0.5 : (b < 32 || run < 1.5) && el < 8.0) return;   /* (warm builds ramp up: Killzone's second start read 13 s at 0.5 s in and took 5.7 s) */
	const double secs = getenv("RECOMP_SHADER_PREP_SECS") ? atof(getenv("RECOMP_SHADER_PREP_SECS")) : 15.0, eta = b > 1 && run > 0 ? (prep_total - (int)b) * run / (b - 1) : 1e6;
	if (prep_force() == 1 || eta > secs) {
		fprintf(stderr, "    gpu: shader prep: %u of %d builds in %.1f s, about %.0f s left: the card\n", b, prep_total, el, eta);
		if (prep_rate <= 0 && b > 1 && run > 0) prep_rate = (b - 1) / run;
		__atomic_store_n(&prep_state, PREP_CARD, __ATOMIC_RELEASE); prep_workers(1);
	} else { fprintf(stderr, "    gpu: shader prep: %u of %d builds in %.1f s, about %.0f s left: no card\n", b, prep_total, el, eta); __atomic_store_n(&prep_state, PREP_QUIET, __ATOMIC_RELEASE); }
}
/* the overlay's view: 0 nothing to show, 1 the card, 2 skipped (building behind the game: the corner line), 3 just
 * finished after showing either (once); done / total builds, seconds left (< 0: not known yet) */
int gfx_gpu_shader_prep(int *done, int *total, double *eta_s) {
	const int st = __atomic_load_n(&prep_state, __ATOMIC_ACQUIRE);
	const int d = (int)__atomic_load_n(&prep_built, __ATOMIC_RELAXED);
	*total = prep_total; *done = d < prep_total ? d : prep_total;
	*eta_s = prep_rate > 0 ? (prep_total - *done) / prep_rate : -1;
	if (st == PREP_FINISHED) { if (!__atomic_exchange_n(&prep_said, 1, __ATOMIC_ACQ_REL)) return 3; return 0; }
	return st == PREP_CARD ? 1 : st == PREP_BACKGROUND ? 2 : 0;
}
void gfx_gpu_shader_prep_skip(void) {   /* the card's Skip (any thread): the game goes on, the builds behind it */
	int c = PREP_CARD;
	if (__atomic_compare_exchange_n(&prep_state, &c, PREP_BACKGROUND, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { fprintf(stderr, "    gpu: shader prep: skipped at %u of %d\n", __atomic_load_n(&prep_built, __ATOMIC_RELAXED), prep_total); prep_workers(0); if (rc.warm_phase == 6) pred_throttle(1); }
}
static void recipes_step(void);   /* (below) */
void gfx_gpu_shader_prep_tick(void) {   /* the window's loop, while the game is paused (under the lock): the warm-up goes on without presents */
	if (gpu() && rc.warm_phase && rc.warm_phase != 5) recipes_step();
}
static void warm_recipes_done(void) {   /* the recipes' warm-up is queued: the predicted shaders next, or done */
	if (!prep_first_all) prep_finish();   /* vc217 first play: the card stays through the predicted pass */
	warm_archive();
	if (predict_on() && gxp_index_count()) {
		rc.warm_phase = 6; rc.pred_at = 0; rc.pred_t0 = rc_us();
		if (!prep_first_all || __atomic_load_n(&prep_state, __ATOMIC_ACQUIRE) != PREP_CARD) pred_throttle(1);
		if (pipe_predict_on()) { pred_states(); if (rc.npst) { rc.stand_vs = stand_in_vs(); rc.stand_fs = stand_in_fs(); } }
		if (prep_first_all) {   /* exact states now known; stand-in builds count too */
			if (!rc.w_need_sh) prep_total = (int)__atomic_load_n(&prep_built, __ATOMIC_RELAXED)
				+ gxp_index_count() * (1 + pred_states_want());   /* recipes all warm: no prep_start ran */
			const int want = pred_states_want();
			if (rc.npst < want) prep_total -= gxp_index_count() * (want - rc.npst);
			prep_total += (rc.stand_vs != 0) + (rc.stand_fs != 0);
			if (__atomic_load_n(&prep_state, __ATOMIC_ACQUIRE) == PREP_CARD) prep_workers(1);
			fprintf(stderr, "    gpu: shader prep vc217: recipes done, predicted pass over %d programs (%d states, stand-vs %d stand-fs %d)\n",
			        gxp_index_count(), rc.npst, rc.stand_vs != 0, rc.stand_fs != 0);
		}
	}
	else { rc.warm_phase = 5; if (prep_first_all) { prep_first_all = 0; prep_finish(); } }
}
static void recipes_warm_slice(uint64_t t0, uint64_t budget) {
	while (rc.warm_phase == 2 && rc_us() - t0 < budget) {   /* each recipe's keys */
		if (rc.warm_at == rc.nr) {   /* which builds aren't warm yet */
			for (int i = 0; i < rc.np; i++) {
				PipeRecipe *q = &rc.p[i];
				if (rc.r[q->vs].wstate != 1 || rc.r[q->fs].wstate != 1) continue;
				q->wkey = warm_pipe_key(q); q->wneed = !*rc_slot(q->wkey ^ WTAG_P);
				if (q->wneed) { rc.r[q->vs].wleft++; if (q->fs != q->vs) rc.r[q->fs].wleft++; rc.w_need_pp++; }
			}
			for (int i = 0; i < rc.nr; i++) { Recipe *r = &rc.r[i]; r->wneed = r->wstate == 1 && (r->wleft || !*rc_slot(r->wkey ^ WTAG_S)); rc.w_need_sh += r->wneed; }
			fprintf(stderr, "    gpu: shader recipes: warm-up: %d of %d shaders translated from the game's files (%d built for this session already or not at this render scale, %d not in the files); %d shaders and %d pipelines aren't warm yet (%.0f ms of the render thread over %.1f s)\n",
			        rc.w_keyed, rc.nr, rc.w_built, rc.w_missing, rc.w_need_sh, rc.w_need_pp, (rc.t_warm + rc_us() - t0) / 1e3, (rc_us() - rc.warm_t0) / 1e6);
			rc.warm_at = 0; if (rc.w_need_sh) { rc.warm_phase = 3; prep_start(); } else warm_recipes_done();
			break;
		}
		Recipe *r = &rc.r[rc.warm_at++];
		if (r->state || (r->snap_mask && !any_scaled())) { r->wstate = 2; rc.w_built++; continue; }   /* (built for this session already; snap variants at 1x) */
		ShaderEntry tmp; ShaderJob sj; const int k = warm_translate((int)(r - rc.r), &tmp, &sj);
		if (k == 1) { r->wkey = warm_shader_key(&sj); usse_spirv_free(&sj.m); r->wstate = 1; rc.w_keyed++; }
		else { r->wstate = 2; rc.w_missing += k < 0; }
	}
	while (rc.warm_phase == 3 && rc_us() - t0 < budget) {   /* the builds, in the order play first used them */
		pthread_mutex_lock(&bq_m); const int queued = bq_low; pthread_mutex_unlock(&bq_m);
		if (queued > prewarm_queue_cap()) break;   /* v109: capped queue (16 on 4 GB, 48 else) */
		if (rc.warm_at == rc.nr) {
			for (int i = 0; i < rc.nr; i++) warm_hold_done(&rc.r[i]);   /* (pipelines whose other shader failed) */
			rc.warm_phase = 4;
			break;
		}
		const int i = rc.warm_at++; Recipe *r = &rc.r[i];
		if (!r->wneed) continue;
		ShaderEntry *e = calloc(1, sizeof *e); ShaderJob sj;
		const int k = e ? warm_translate(i, e, &sj) : -1;
		if (k != 1 || warm_shader_key(&sj) != r->wkey) {   /* (not as it was keyed: its pipelines go unbuilt) */
			rc.w_fail++;
			if (k == 1) usse_spirv_free(&sj.m);
			free(e); r->wneed = 0;
			for (int l = r->pipes; l; l = rc.l[l - 1].next) { PipeRecipe *q = &rc.p[rc.l[l - 1].pipe];
				if (!q->wneed || q->wdone) continue;
				q->wdone = 1; Recipe *o = &rc.r[q->vs == i ? q->fs : q->vs]; if (o != r && --o->wleft == 0) warm_hold_done(o); }
			continue;
		}
		e->warm = 1; e->wrefs = 2; e->wkey = r->wkey; r->we = e; r->wheld = 1;   /* (two references: its build's and the warm-up's, until its pipelines are made) */
		shader_enqueue(&sj, 2); rc.w_sh++;
		for (int l = r->pipes; l; l = rc.l[l - 1].next) { PipeRecipe *q = &rc.p[rc.l[l - 1].pipe];
			if (q->wneed && !q->wdone && rc.r[q->vs].we && rc.r[q->fs].we) warm_pipe(q); }
		if (!r->wleft) warm_hold_done(r);
	}
	if (rc.warm_phase == 4) {
		pthread_mutex_lock(&bq_m); const int left = bq_low; pthread_mutex_unlock(&bq_m);
		if (!left) { fprintf(stderr, "    gpu: shader recipes: warm-up done: %d shaders and %d pipelines built from the game's files and released (%d shaders not as keyed), %.1f s after the index was ready (%.0f ms of the render thread)\n", rc.w_sh, rc.w_pp, rc.w_fail, (rc_us() - rc.warm_t0) / 1e6, rc.t_warm / 1e3); warm_recipes_done(); }
	}
	while (rc.warm_phase == 6 && rc_us() - t0 < budget) {   /* every other fragment program in the game's files, in its predicted variant */
		pthread_mutex_lock(&bq_m); const int queued = bq_low, game = bq_inflight - bq_low; pthread_mutex_unlock(&bq_m);
		if (queued > 16 || (game > 0 && __atomic_load_n(&prep_state, __ATOMIC_ACQUIRE) != PREP_CARD)) break;   /* (behind the game: none added while its builds fly; under the first-all card the game is paused) */
		if (rc.pred_at >= gxp_index_count()) { rc.warm_phase = 7; break; }
		predict_warm(gxp_index_hash_at(rc.pred_at++));
	}
	if (rc.warm_phase == 7) {
		pthread_mutex_lock(&bq_m); const int left = bq_low; pthread_mutex_unlock(&bq_m);
		if (!left) {
			rc.warm_phase = 5;
			fprintf(stderr, "    gpu: shader recipes: predicted shaders: %d fragment programs in the game's files without a recipe -- %d shaders built and released, %d warm already, %d not translated (%d programs had recipes); %d vertex PA shaders built, %d warm; %d pipelines in %d states built, %d warm already; %.1f s\n",
			        rc.p_frag, rc.p_sh, rc.p_warm, rc.p_fail, rc.p_recorded, rc.p_vert, rc.p_vert_warm, rc.p_pp, rc.npst, rc.p_pp_warm, (rc_us() - rc.pred_t0) / 1e6);
			if (rc.stand_vs) { warm_unref(rc.stand_vs); rc.stand_vs = 0; }
			if (rc.stand_fs) { warm_unref(rc.stand_fs); rc.stand_fs = 0; }
			pred_throttle(0);
			if (prep_first_all) { warm_drain(); prep_first_all_marker(); prep_first_all = 0; prep_finish(); }
		}
	}
}
static int cmp_int(const void *a, const void *b) { const int x = *(const int *)a, y = *(const int *)b; return (x > y) - (x < y); }
static void recipes_step(void) {   /* each present: the programs registered since, and a slice of the builds they allow */
	if (!recipes_on() || (recipes_load(), rc.state <= 0) || bq_workers < 0) { pthread_mutex_lock(&reg_m); reg_qn = 0; pthread_mutex_unlock(&reg_m); return; }   /* (no build workers: it would all be built on the render thread) */
	if ((recipes_verify() && gpu_frame_no % 300 == 0) || gpu_frame_no % 1800 == 0)
		/* vc217 census: prove whether warm/predict actually covers draws (build_wait = hitch time) */
		fprintf(stderr, "    gpu: recipes census vc217: frame %llu: draws waited %.0f ms for builds so far; %d prebuilt shaders and %d pipelines used; %d records new this session; %d fragment shaders the prediction missed; table %d shaders %d pipelines; predicted %d shaders %d pipelines (%d warm)\n",
		        (unsigned long long)gpu_frame_no, __atomic_load_n(&build_wait_total, __ATOMIC_RELAXED) / 1e6, rc.used_sh, rc.used_pp, rc.recorded, rc.p_missed,
		        nshaders, npipelines, rc.p_sh + rc.p_vert, rc.p_pp, rc.p_warm + rc.p_vert_warm);
	warm_drain();
	prep_update();
	static uint64_t budget; if (!budget) { const char *e = getenv("RECOMP_SHADER_PREBUILD_MS"); budget = (uint64_t)((e && atof(e) > 0 ? atof(e) : 2.0) * 1000); }
	pthread_mutex_lock(&reg_m);
	if (reg_qn && rc.nreg + reg_qn > rc.reg_cap) { int c = rc.reg_cap ? rc.reg_cap : 8192; while (c < rc.nreg + reg_qn) c *= 2; uint32_t *g = realloc(rc.reg, c * sizeof *g); if (g) { rc.reg = g; rc.reg_cap = c; } }
	if (reg_qn && rc.nreg + reg_qn <= rc.reg_cap) { memcpy(rc.reg + rc.nreg, reg_q, reg_qn * sizeof *reg_q); rc.nreg += reg_qn; }
	reg_qn = 0;
	pthread_mutex_unlock(&reg_m);
	const uint64_t slice = __atomic_load_n(&prep_state, __ATOMIC_ACQUIRE) == PREP_CARD ? 50000 : budget;   /* vc217: under the card, scan fast */
	if (rc.reg_at == rc.nreg && rc.work_at == rc.nwork && rc.preg_at == rc.npreg) {   /* nothing to do: once its builds are done, the burst's summary */
		rc.nreg = rc.reg_at = rc.nwork = rc.work_at = rc.npreg = rc.preg_at = 0;
		if (rc.burst) {
			pthread_mutex_lock(&bq_m); const int left = bq_low; pthread_mutex_unlock(&bq_m);
			if (!left) {
				rc.burst = 0;
				if (rc.built_sh || rc.built_pp || rc.built_pred) fprintf(stderr, "    gpu: shader recipes: %d registered programs had recipes: %d shaders and %d pipelines built, and %d predicted shaders for programs without one, in %.1f s (%.0f ms of it on the render thread), %d built already, %d passed over, %d stale; draws have used %d prebuilt shaders and %d pipelines so far\n",
				        rc.regs, rc.built_sh, rc.built_pp, rc.built_pred, (rc_us() - rc.burst_t0) / 1e6, rc.t_render / 1e3, rc.have, rc.skipped, rc.stale, rc.used_sh, rc.used_pp);
			}
		}
		if (rc.warm_phase && rc.warm_phase != 5) recipes_warm(rc_us(), slice);   /* (between levels' registrations: the warm-up) */
		return;
	}
	if (!rc.burst) { rc.burst_t0 = rc_us(); rc.t_render = 0; rc.regs = rc.built_sh = rc.built_pp = rc.have = rc.skipped = rc.stale = rc.built_pred = 0; }
	rc.burst = 1;
	const uint64_t t0 = rc_us();
	while (rc_us() - t0 < budget) {
		if (rc.reg_at < rc.nreg) { rc_registered(rc.reg[rc.reg_at++]); rc.work_sorted = 0; }
		else if (rc.work_at < rc.nwork) {
			if (!rc.work_sorted) { qsort(rc.work + rc.work_at, (size_t)(rc.nwork - rc.work_at), sizeof *rc.work, cmp_int); rc.work_sorted = 1; }   /* (a recipe file is in the order play first used each: the build queue gets them so) */
			recipe_try(rc.work[rc.work_at++]);
		} else if (rc.preg_at < rc.npreg) { predict_registered(rc.preg[rc.preg_at][0], rc.preg[rc.preg_at][1]); rc.preg_at++; }
		else break;
	}
	rc.t_render += rc_us() - t0;
}
void gfx_gpu_build_status(double *wait_ms, double *total_ms, int *inflight) {
	const uint64_t t = __atomic_load_n(&build_wait_since, __ATOMIC_RELAXED), now = SDL_GetTicksNS();
	*wait_ms = t ? (now - t) / 1e6 : 0;
	*total_ms = __atomic_load_n(&build_wait_total, __ATOMIC_RELAXED) / 1e6 + *wait_ms;
	pthread_mutex_lock(&bq_m); *inflight = bq_inflight - bq_low; pthread_mutex_unlock(&bq_m);   /* (the recipes' prebuilds aren't the game waiting) */
}
void gfx_gpu_draw(const GfxDraw *d) {
	if (!gpu() || !scene_entry) { if (!gpu() || scene_soft) gfx_soft_draw(d); return; }   /* (no target and no software scene: nothing begun to draw into -- dropped) */
	disp_note(DISP_DRAWS);
	if (ao_scene) ao_note_draw(d);   /* the main scene's camera, for its ambient occlusion */
	if (d->clip_mode == 0x40000000u) return;   /* SCE_GXM_REGION_CLIP_ALL: nothing drawn (gfx_soft.c's record_tri agrees); scene_first_draw untouched so the next real draw still clears if it's the scene's first */
	{ /* Senran v112 Shadow Half/Off: skip the learned caster scene (Half:
	   * every second presented frame; the view pass is reused then too).
	   * Match is strict (depth surface + size + non-presented); Off also
	   * white-binds receivers, so an unlearned pass still shows no shadow. */
		int sm = shadow_mode();
		if (sm && shadow_scene_match(shadow_learned, shadow_nlearned,
		        scene_target.ds_data, scene_target.width, scene_target.height, scene_hud)) {
			/* kedip diag: distinct frames skipped vs ran, so a
			 * Shadow Half alternate-frame pattern reads ~30/30
			 * per 60 presents instead of only a draw total */
			if (shadow_pass_skip(sm, 1, gpu_frame_no)) {
				fx_stats.shadow_pass_skipped_draws++;
				if (kedip_stats.shadow_skip_last != gpu_frame_no) {
					kedip_stats.shadow_skip_last = gpu_frame_no;
					kedip_stats.shadow_skip_frames++;
				}
				return;
			}
			if (kedip_stats.shadow_run_last != gpu_frame_no) {
				kedip_stats.shadow_run_last = gpu_frame_no;
				kedip_stats.shadow_run_frames++;
			}
		}
	}
	if (scene_trace_addr) fprintf(stderr, "gpu trace addr:   target draw %d v=%#x f=%#x prim=%#x count=%u\n",
		++scene_trace_draw, d->vprog, d->fprog, d->prim, d->count);
	/* SCE_GXM_PRIMITIVE_POINTS: point sprites, expanded to quads on the CPU by gfx_soft.c's
	 * render_points_interp (the pipelines here are triangle lists; a few dozen sprites per prompt).
	 * Uncharted's swipe prompts draw this way into a widget-sized target (see gfx_soft.c) */
	g_points_draw = 0;
	if (gfx_prim_kind(d->prim) == GFX_PRIM_POINTS) {   /* RECOMP_GPU_NO_POINTS=1 drops them instead: the A/B of what the fallback costs (the target comes down and goes back up around each point draw) */
		static int no_points = -1, soft_points = -1; if (no_points < 0) { no_points = getenv("RECOMP_GPU_NO_POINTS") != 0; soft_points = getenv("RECOMP_GPU_SOFT_POINTS") != 0; }
		if (no_points) return;
		if (soft_points) { soft_fallback(d, "point sprites"); return; }   /* RECOMP_GPU_SOFT_POINTS=1: the software path's sprites, as before */
		g_points_draw = 1;   /* on the GPU: six vertices a point, the corner offsets in the vertex shader (usse_spirv_set_points) */
	}
	uint64_t td0 = us_now(), tf0 = t_flush;
	{ static int memo_hooks; if (!memo_hooks) { memo_hooks = 1;   /* usse_get lookup memo (usse_memo.h) */
	    const UsseWatchHooks hooks = { gwatch_on, gwatch_protect, gwatch_unchanged };
	    usse_set_watch_hooks(&hooks); } }
	const UsseProgram *vp = usse_get(d->vprog), *fp = usse_get(d->fprog);
	int mob_kind = mob_low_classify(d, vp, fp);   /* vc217: tag EN00 body/matched outline at mob_res_pct, never skip */
	int fx_candidate = 0, fx_parity = 0;   /* fx_parity: always 0 since parity thinning was removed (kedip) */
	const UsseVertexLayout *vl = usse_vertex_layout(vp);
	const UsseFragLayout *fl = usse_fragment_layout(fp);
	const int raw_color = usse_fragment_raw_color(fl);
	const int raw_f16 = raw_color && (scene_target.format & 0xF1800000u) == 0x01000000u && gfx_target_bpp(&scene_target) == 8;
	if (raw_f16 && d->blend.present) { soft_fallback(d, "raw-word colour with blending"); return; }
	if (raw_f16 && !target_switch_kind(scene_entry, TK_F16RAW)) { soft_fallback(d, "raw-word target storage"); return; }
	if (!raw_f16 && scene_entry->kind == TK_F16RAW && !target_switch_kind(scene_entry, TK_F16)) { soft_fallback(d, "float target storage"); return; }
	{ /* Senran v112 Effects Dikurangi/Mati: skip/thin the transparent
	   * depth-tested effect layer only (effects_shadow.h classification:
	   * presented scene, blended/FRAGCOLOR/points, no depth write, depth
	   * tested, no stencil writes/query). 2D/UI/dialogue/HUD (depth
	   * ALWAYS), opaque world/characters and offscreen scenes are kept. */
		int em = effects_mode();
		{ /* vc217: census also in Full (fx_skip(FX_FULL) is always 0, so
		   * nothing is skipped and visuals are exact) -- before
		   * this fx_effect_draws_s was 0 in every Full log, blinding
		   * particle-drop diagnosis on T612 (pass_ms 8.5->22.3 ms at
		   * equal/lower draws, fx counter 0). Classification is a few
		   * field reads per draw. */
			FxDrawInfo fi = { scene_hud,
				d->blend.present && (d->blend.color_func || d->blend.alpha_func),
				fl && fl->frag_color_used && !(d->blend.present && (d->blend.color_func || d->blend.alpha_func)),
				g_points_draw, d->depth_write, d->depth_func,
				(d->stencil_fail || d->depth_fail || d->depth_pass
				 || (d->two_sided_stencil && (d->back_stencil_fail || d->back_depth_fail || d->back_depth_pass))) != 0,
				d->vis_addr != 0, d->fp_disabled, d->count };
			fx_rej[fx_reject(&fi)]++;
			/* kedip diag aggregate: depth-ALWAYS blended presented
			 * draws (UI/cutin/transformation-lettering candidates)
			 * by blend bucket; counting only, behaviour unchanged */
			if (kedip_ui_always_blend(&fi))
				kedip_stats.ui_always[kedip_ui_blend_bucket(fi.blended,
					d->blend.present ? d->blend.color_func : 0,
					d->blend.present ? d->blend.color_src : 0,
					d->blend.present ? d->blend.color_dst : 0,
					fl && fl->frag_color_used)]++;
			if (fx_is_effect(&fi)) {
				if (fx_seq_frame != gpu_frame_no) { fx_seq_frame = gpu_frame_no; fx_seq = 0; }
				fx_seq++;   /* per-frame effect sequence, diag only now */
				fx_stats.fx_effect_draws++;
				if (em == FX_OFF) { fx_stats.fx_skipped++; return; }
				if (em == FX_REDUCED) fx_candidate = 1;   /* vc217: 0.5x layer; fallback whole at scene scale, never parity-thinned (kedip) */
				/* FX_FULL: untagged, exact */
			}
		}
	}

	/* secondary programs run on the CPU regardless of backend (see usse_spirv.h): this resolves
	 * dependent-sampler texture-unit assignment too, which the translator needs up front */
	UsseDraw vdraw, fdraw;   /* v72 lean: setup_registers memsets sa+sa_unit (the whole struct) */
	if (!(cpu_lean() & 2)) { memset(&vdraw, 0, sizeof vdraw); memset(&fdraw, 0, sizeof fdraw); }
	sync_draw_reads(d, 0, fp);   /* (the SA words below, the vertex streams the rings copy) */
	usse_setup_registers(vp, &vdraw, d->vuniforms, d->vubuf);
	usse_setup_registers(fp, &fdraw, d->funiforms, d->fubuf);
	UsseInst scratch;
	if (!(cpu_lean() & 2) || usse_program_nsec(vp)) { memset(&scratch, 0, sizeof scratch); usse_run_secondary(vp, &scratch, &vdraw); }
	if (!(cpu_lean() & 2) || usse_program_nsec(fp)) { memset(&scratch, 0, sizeof scratch); usse_run_secondary(fp, &scratch, &fdraw); }

	uint32_t sa_buf[256]; const uint32_t *sa_for_smp = sa_buf;
	{ int dep = 0; if (cpu_lean() & 2) { uint64_t o = 0; for (int i = 0; i < 256; i += 8) { uint64_t w; memcpy(&w, &fdraw.sa_unit[i], 8); o |= w; } dep = o != 0; }
	  if ((cpu_lean() & 2) && !dep) sa_for_smp = (const uint32_t *)fdraw.sa;   /* identical words, no 256-loop copy */
	  else for (int i = 0; i < 256; i++) sa_buf[i] = fdraw.sa_unit[i] ? fdraw.sa_unit[i] - 1u : fdraw.sa[i].u; }
	uint32_t cube_mask = 0; for (int i = 0; i < 16; i++) if (d->tex[i].data && ((d->tex[i].u_mode >> 4) & 3) == 3) cube_mask |= 1u << i;
	/* the vertex program's own (GfxDraw.vtex; its dependent units from vdraw's table, as the fragment's) */
	uint32_t vsa_buf[256]; const uint32_t *vsa_for_smp = vsa_buf;
	{ int dep = 0; if (cpu_lean() & 2) { uint64_t o = 0; for (int i = 0; i < 256; i += 8) { uint64_t w; memcpy(&w, &vdraw.sa_unit[i], 8); o |= w; } dep = o != 0; }
	  if ((cpu_lean() & 2) && !dep) vsa_for_smp = (const uint32_t *)vdraw.sa;
	  else for (int i = 0; i < 256; i++) vsa_buf[i] = vdraw.sa_unit[i] ? vdraw.sa_unit[i] - 1u : vdraw.sa[i].u; }
	uint32_t vcube_mask = 0; for (int i = 0; i < 16; i++) if (d->vtex[i].data && ((d->vtex[i].u_mode >> 4) & 3) == 3) vcube_mask |= 1u << i;
	/* cube maps: uploaded as 6-layer 2D arrays and face-selected in the shader (a real cube texture
	 * sampled as unbound -- solid magenta -- on Metal); RECOMP_GPU_NO_CUBE=1 sends such draws to the
	 * software path instead */
	static int gpu_cube = -1; if (gpu_cube < 0) gpu_cube = getenv("RECOMP_GPU_NO_CUBE") == 0;
	if ((cube_mask || vcube_mask) && !gpu_cube) { soft_fallback(d, "cube map texture"); return; }
	/* FRAGCOLOR_USED: the program starts from the framebuffer's colour at its pixel (the hardware's
	 * programmable blending): the translator reads it from tile memory (fetch mode 2, Metal: nothing
	 * to do here) or fetches it from a copy of the colour target taken just before the draw (mode 1,
	 * below; see fetch_mode); RECOMP_GPU_NO_FETCH=1 sends such draws to the software path instead.
	 * (In mode 1 two triangles of one draw covering a pixel both read the pre-draw colour; the hardware
	 * and mode 2 read the first's result -- convex light volumes and full-screen passes don't overlap
	 * themselves.) */
	static int gpu_fetch = -1; if (gpu_fetch < 0) gpu_fetch = getenv("RECOMP_GPU_NO_FETCH") == 0;
	if (fl && fl->frag_color_used && !gpu_fetch) { soft_fallback(d, "framebuffer colour (FRAGCOLOR)"); return; }
	__atomic_add_fetch(&n_gpu_draws, 1, __ATOMIC_RELAXED); n_gpu_indices += d->count;
	t_setup += us_now() - td0;
	uint64_t tsh0 = us_now();
	/* render scale > 1: the units that read a GPU render target's bytes at another texel size,
	 * point-sampled (usse_spirv.c's snap_fetch: their reads at the 1x pixel centre) */
	uint32_t snap_mask = 0;
	if (any_scaled()) for (int i = 0; i < 16; i++) {
		const GfxTexture *tx = &d->tex[i]; uint32_t tb;
		if (!tx->data || (cube_mask >> i & 1) || tx->min_filter || tx->mag_filter || !(tb = (uint32_t)gfx_texture_bpp(tx))) continue;
		for (int k = 0; k < ntargets; k++) {
			TargetEntry *te = &targets[k]; if (!te->color || !TSCALED(te)) continue;   /* (a target at 1x: its texels are the bytes' size) */
			GfxTarget tg = target_entry_as_gfx(te); uint32_t bpp = (uint32_t)gfx_target_bpp(&tg);
			if (tx->data >= te->addr && tx->data < te->addr + bpp * te->width * te->height && bpp != tb) { snap_mask |= 1u << i; break; }
		}
	}
	VfPlan plan; vf_plan(d, vl, usse_program_pa_words(vp), &plan);   /* the vertex data path (above) picks the vertex shader variant */
	ShaderEntry *vs = get_shader(d->vprog, vp, 0, vl, 0, vsa_for_smp, -1, vcube_mask, 0, plan.gpu ? &plan.vf : 0, plan.hash);
	if (plan.gpu && (!vs || (!shader_pending(vs) && !vs->ok))) { plan.gpu = 0; vs = get_shader(d->vprog, vp, 0, vl, 0, vsa_for_smp, -1, vcube_mask, 0, 0, 0); }   /* (a layout the fetch prologue refused: the packer's variant, as before) */
	/* fetch mode 1 (no framebuffer read: Vulkan) and a FRAGCOLOR program whose use of the colour it reads is a
	 * blend the blend unit can do (usse_fragment_fb_blend -- Uncharted's deferred lights add into the HDR target,
	 * its particles alpha-blend into it in the shader): that variant and blend, instead of a copy of the whole
	 * target before the draw. Additive blends stay on float targets (an 8-bit one clamps the source before
	 * blending, while the Vita clamps the result); alpha lerps can also use linear U8 targets and need the blend
	 * unit so overlapping primitives in one draw see each other's results. No GXM blend of the draw's own.
	 * The Vita rounds each result to the target's format
	 * (U2F10F10F10's 5-bit mantissas), the blend unit keeps F16 between draws: a little more precise.
	 * An 8-bit program (TY_U8) into an RGBA8 target too: both saturate, the Vita's SOP2s and the UNORM blend unit
	 * (usse.c's fb_blend_u8 -- Persona 4 Dancing's ~285 FRAGCOLOR copies a frame on its stages).
	 * RECOMP_GPU_NO_ADDITIVE=1: the copies. */
	static int no_additive = -1; if (no_additive < 0) no_additive = getenv("RECOMP_GPU_NO_ADDITIVE") != 0;
	const int fb_raw = fl && fl->frag_color_used && fetch_mode() == 1 && !no_additive
	               && !(d->blend.present && (d->blend.color_func || d->blend.alpha_func)) ? usse_fragment_fb_blend(fp) : 0;
	int fb_blend = fb_raw;
	if (fb_blend == USSE_FB_LERP_KEEP && scene_entry->kind == TK_F16 && keep_alpha_blend_needs_copy()) fb_blend = 0;
	/* (local-forkport2: ours -- an 8-bit program on an RGBA8 target, a float one on F16/HDR10 -- or Tzeentchnet 338a651's
	 * alpha-lerp blends on a linear U8 target) */
	g_fzero_draw = ((fl && fl->color_type == 0 /* TY_U8 */ ? scene_entry->kind == TK_U8 : (scene_entry->kind == TK_F16 || scene_entry->kind == TK_HDR10))
	                || (scene_entry->kind == TK_U8 && fb_blend >= USSE_FB_LERP_KEEP && fb_blend <= USSE_FB_LERP_ALL)) ? fb_blend : 0;
	const int fzero_pre_stencil = g_fzero_draw;   /* v88 log-only classification below */
	if (g_fzero_draw == USSE_FB_LERP_ALL && (d->stencil_fail || d->depth_fail || d->depth_pass)) g_fzero_draw = 0;   /* (its alpha's second draw re-tests depth EQUAL and must find the stencil unchanged) */
	if (fl && fl->frag_color_used) {   /* v88 log-only: first matching reason, in the order the gates above apply */
		if (g_fzero_draw) v88c[V88_FB_ACC]++;
		/* kedip diag: alpha-squared fb-blend classes in the
		 * presented scene (suspect for skill/lettering flicker) */
		if (scene_hud && (g_fzero_draw == USSE_FB_ADD_ASQ || g_fzero_draw == USSE_FB_LERP_ASQ))
			kedip_stats.fb_asq++;
		else if (fetch_mode() != 1) v88c[V88_FB_REJ_MODE]++;
		else if (no_additive) v88c[V88_FB_REJ_OFF]++;
		else if (d->blend.present && (d->blend.color_func || d->blend.alpha_func)) v88c[V88_FB_REJ_OWNBLEND]++;
		else if (!fb_raw) v88c[V88_FB_REJ_UNCLASS]++;
		else if (!fb_blend) v88c[V88_FB_REJ_KEEPF16]++;
		else if (!fzero_pre_stencil) v88c[V88_FB_REJ_KIND]++;
		else v88c[V88_FB_REJ_STENCIL]++;
	}
	if (g_fzero_draw) {
		static uint32_t told[64]; static int ntold; uint32_t h = usse_program_hash(fp); int seen = 0;
		static const char *what[8] = { "", "adds to it: ONE/ONE", "adds to it, alpha replaced: ONE/ONE, alpha ONE/ZERO", "blends over it, alpha kept: ONE/ONE_MINUS_SRC_ALPHA", "blends over it: ONE/ONE_MINUS_SRC_ALPHA", "blends over it, alpha too: ONE/ONE_MINUS_SRC_ALPHA, then its alpha added", "adds to it, alpha squared: ONE/ONE, alpha ONE/DST_ALPHA", "blends over it, alpha squared: ONE/ONE_MINUS_SRC_ALPHA, alpha SRC_ALPHA/DST_ALPHA" };
		for (int i = 0; i < ntold; i++) if (told[i] == h) seen = 1;
		if (!seen && ntold < 64) { told[ntold++] = h; fprintf(stderr, "    gpu: fragment %#x reads the framebuffer and %s blending, no copy\n", d->fprog, what[g_fzero_draw]); }
	}
	ShaderEntry *fs = get_shader(d->fprog, fp, vp, vl, fl, sa_for_smp, scene_entry->kind, cube_mask, snap_mask, 0, 0);
	{	/* RECOMP_GXM_PATCHER_LOG=1: each fragment program's first draw, against when the game's shader patcher made it (hooks.c gxm_fp_create) */
		static int on = -1; if (on < 0) on = getenv("RECOMP_GXM_PATCHER_LOG") != 0;
		if (on) { static uint32_t seen[4096]; static int ns; int k = 0; for (; k < ns && seen[k] != d->fprog; k++) {}
			if (k == ns) { extern uint64_t display_frames(void); if (ns < 4096) seen[ns++] = d->fprog; fprintf(stderr, "    gpu: first draw of fragment gxp %#x frame %llu\n", d->fprog, (unsigned long long)display_frames()); } }
	}
	if (g_fzero_draw) n_batch_additive++;
	g_fzero_draw = 0;
	if (d->blend.present) { n_blended_draws++; if (fs && fs->nsmp > 0) n_blended_smp += (uint64_t)fs->nsmp; }   /* Senran v86 */
	t_shader += us_now() - tsh0;
	{	/* RECOMP_GPU_FORCE_SKIP=n[,n...]: those draws (1-based over every draw this backend is handed: a replay's numbering)
		 * skipped as if their shader or pipeline were still being built, where skip_lossless allows it -- the async skip on
		 * demand, for a replay (whose builds are synchronous) of what only a live session's timing does */
		static uint32_t nd; nd++;
		static const char *fsk = (const char *)1; if (fsk == (const char *)1) fsk = getenv("RECOMP_GPU_FORCE_SKIP");
		if (fsk) for (const char *p = fsk; *p; ) { char *e; unsigned long v = strtoul(p, &e, 10); if (e == p) break;
			if (v == nd && skip_lossless()) { async_skip(d, "RECOMP_GPU_FORCE_SKIP"); fprintf(stderr, "    gpu: draw %u skipped (forced)\n", nd); return; }
			p = *e == ',' ? e + 1 : e; }
	}
	if (shader_pending(vs) || shader_pending(fs)) {   /* (gpu_async) */
		if (skip_lossless()) { async_skip(d, "a shader is being built"); return; }
		if (!gpu_overlap()) { if (vs) build_wait(&vs->pending); if (fs) build_wait(&fs->pending); }   /* (gpu_overlap: the flush waits) */
	}
	if (!vs || !fs || (!shader_pending(vs) && !vs->ok) || (!shader_pending(fs) && !fs->ok)) { soft_fallback(d, "program not translated"); return; }   /* translator doesn't cover this pair yet */
	/* the pipeline, before anything below touches the rings or the targets: a draw whose pipeline is still being built is skipped whole */
	/* ds_format 0 (an old capture, or a surface we never saw ourselves): both planes present, as before */
	int ds_depth_ok = !scene_target.ds_data || (scene_target.ds_format & 0x00044000u) != 0;
	int ds_stencil_ok = !scene_target.ds_data || (scene_target.ds_format & 0x00022000u) != 0;
	/* SceGxmCullMode names the NDC winding to cull. The pipeline's clockwise front face instead
	 * matches GXM's post-viewport front/back stencil sense, so the corresponding SDL cull face is
	 * inverted here. RECOMP_GPU_CULL_SWAP=1 keeps the opposite mapping for diagnosis. */
	static int swap = -1; if (swap < 0) swap = getenv("RECOMP_GPU_CULL_SWAP") != 0;
	int cull_sdl = g_points_draw ? SDL_GPU_CULLMODE_NONE : d->cull == 1 ? (swap ? SDL_GPU_CULLMODE_BACK : SDL_GPU_CULLMODE_FRONT)
	             : d->cull == 2 ? (swap ? SDL_GPU_CULLMODE_FRONT : SDL_GPU_CULLMODE_BACK) : SDL_GPU_CULLMODE_NONE;
	uint64_t tp0 = us_now();
	PipeEntry *pipe = get_pipeline(d, vs, fs, scene_target.depth != 0, scene_entry->kind, ds_depth_ok, ds_stencil_ok, cull_sdl, -1, 0);
	t_pipe += us_now() - tp0;
	if (pipeline_pending(pipe)) {
		if (skip_lossless()) { async_skip(d, "its pipeline is being built"); return; }
		if (!gpu_overlap()) build_wait(&pipe->pending);   /* (gpu_overlap: recorded pending, the flush waits) */
	}
	if (!pipe || (!pipeline_pending(pipe) && !pipe->pipe)) { soft_fallback(d, "no pipeline"); return; }
	/* A fragment LDST pointer inside a GPU colour target uses that target's sampled-image fast path.
	 * With RECOMP_GPU_FRAG_LDST_MEM=1 (a pack opt-in: Gundam Breaker 3) any other valid pointer is copied to the common
	 * guest-memory window ring below; without it such a draw is drawn in software, as before. */
	TargetEntry *ldst_te[8] = {0}; uint32_t ldst_win[8][4]; memset(ldst_win, 0, sizeof ldst_win);
	uint32_t ldst_mem[8] = {0}; int nldst_mem = 0;
	for (int k = 0; k < fs->nldst && k < 8; k++) {
		uint32_t base = fdraw.sa[fs->ldst_sa[k] & 255].u, ptr = base + 4; TargetEntry *te = 0; uint32_t bpp = 0;
		for (int ti = 0; ti < ntargets; ti++) {
			TargetEntry *x = &targets[ti]; if (!x->color || (x->kind != TK_F16 && x->kind != TK_U8)) continue;
			GfxTarget tg = target_entry_as_gfx(x); uint32_t b = (uint32_t)gfx_target_bpp(&tg);
			if (ptr >= x->addr && ptr < x->addr + b * x->width * x->height && (!te || x->gen > te->gen)) { te = x; bpp = b; }
		}
		const int usable = te && te != scene_entry && ((te->kind == TK_F16 && bpp == 8) || (te->kind == TK_U8 && bpp == 4));
		if (!frag_ldst_mem_on() && (fs->frag_ldst_storage || !usable)) {   /* (the guest-memory windows are a pack opt-in: the scene's own target or one of another format has newer bytes on the GPU than in guest memory) */
			soft_fallback(d, fs->frag_ldst_storage ? "fragment LDST storage-only variant (RECOMP_GPU_FRAG_LDST_MEM=1 opts in)" : "fragment LDST outside a GPU colour target"); return;
		}
		if (!fs->frag_ldst_storage && usable) {
			ldst_te[k] = te;
			ldst_win[k][0] = te->addr; ldst_win[k][1] = bpp * te->width * te->height; ldst_win[k][2] = bpp * te->width; ldst_win[k][3] = (te->kind == TK_F16 ? 1u : 0u) | bpp << 8;
		} else {
			if (!base || base > 0xFFFFFFFFu - USSE_LDST_WINDOW) continue;   /* an unavailable optional window reads zero, as vertex LDST does */
			if (fs->frag_ldst_storage && te) target_sync_for_cpu(te);   /* storage-only variants need the target's current bytes in guest memory */
			ldst_mem[k] = base; nldst_mem++;
			ldst_win[k][0] = base; ldst_win[k][1] = USSE_LDST_WINDOW; ldst_win[k][3] = 0x80000000u;
		}
	}
	for (int k = 0; k < fs->nldst && k < 8; k++) if (ldst_te[k]) target_sync_for_gpu(ldst_te[k]);   /* (its newest bytes may be in guest memory: a software draw) */
	/* guest memory newer than the scene's target (a software draw; in a replay, a memory record
	 * restored over it -- ~20 ms of Unit 13's frame 757 replay, which the live game doesn't have) */
	{ uint64_t ts0 = us_now(), tf1 = t_flush; target_sync_for_gpu(scene_entry); t_scene_sync += us_now() - ts0 - (t_flush - tf1); }

	/* RECOMP_GFX_CHECK=1: snapshot guest memory (the agreed-upon pre-draw state, just synced
	 * above) in the target's own raw format, so the comparison below can run the software path
	 * on an exact copy of what the GPU is about to draw onto, then diff the two results. */
	uint8_t *check_pre = 0; uint32_t check_pre_bytes = 0;
	if (gfx_check_on() && scene_entry->addr) {
		GfxTarget gt = target_entry_as_gfx(scene_entry);
		check_pre_bytes = (uint32_t)gfx_target_bpp(&gt) * scene_entry->width * scene_entry->height;
		check_pre = malloc(check_pre_bytes);
		if (!check_pre) { oom_log("gfx check snapshot", check_pre_bytes); check_pre_bytes = 0; }
		else { target_sync_for_cpu(scene_entry);   /* the GPU texture is the current state; guest memory may be draws behind */
		memcpy(check_pre, G(scene_entry->addr), check_pre_bytes); }
	}

	/* the draw's vertices and indices into the rings (one persistent storage buffer and its transfer buffer
	 * each; a fresh pair per draw cost 49 ms of a 206 ms frame). GPU-side fetch (vf_plan, the default): the
	 * raw streams of the index range [lo, hi], one memcpy each, and the game's own indices verbatim
	 * (16-bit as 16-bit; a strip or fan expanded into a 32-bit list by gfx.h's gfx_prim_tri, in the order of
	 * gfx_soft.c's render_interp) -- gl_VertexIndex is the vertex's own index, first_vertex 0, the shader
	 * subtracts lo (UsseDrawUniforms.vfetch) to find its record in each stream's copy. CPU packer (the plan
	 * declined, or RECOMP_GPU_CPU_VFETCH=1): one PA record per vertex of [lo, hi] packed exactly like
	 * gfx_soft.c's fetch_interp (gfx_vertex_pack), pa_words each, the triangles as 32-bit indices rebased by
	 * lo, the draw starting at its first record (gl_VertexIndex counts from first_vertex); a sparse range
	 * (more records than indices) packs one record per index instead. */
	uint32_t ntri = plan.ntri, pos[3];
	if (!ntri) { free(check_pre); return; }
	uint64_t tv0 = us_now();
	uint32_t npa = (uint32_t)vs->pa_words, nverts, need_words;
	if (!vring) {
		SDL_GPUBufferCreateInfo rci = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = VRING_WORDS * 4 };
		vring = SDL_CreateGPUBuffer(gpu(), &rci);
		SDL_GPUTransferBufferCreateInfo rxi = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = VRING_WORDS * 4 };
		vring_xfer = SDL_CreateGPUTransferBuffer(gpu(), &rxi);
		if (!vring || !vring_xfer) { free(check_pre); soft_fallback(d, "no vertex ring"); return; }
	}
	uint32_t lo = plan.lo, hi = plan.hi, nuniq = hi - lo + 1, nidx = plan.nidx, nrec = 0;
	int kind = gfx_prim_kind(d->prim), indexed, isize = 4;   /* isize: the index ring's element size for this draw */
	if (plan.gpu) { indexed = 1; need_words = plan.words; if (!d->index_format && (kind == GFX_PRIM_TRIANGLES || kind == GFX_PRIM_EDGES)) isize = 2; }
	else { indexed = !g_points_draw && nuniq <= nidx && nidx <= IRING_WORDS && !no_indexed(); nrec = indexed ? nuniq : nidx; need_words = nrec * npa; }
	if (need_words > VRING_WORDS) { free(check_pre); soft_fallback(d, "draw larger than the vertex ring"); return; }
	if (indexed && !iring) {
		SDL_GPUBufferCreateInfo ici = { .usage = SDL_GPU_BUFFERUSAGE_INDEX, .size = IRING_WORDS * 4 };
		iring = SDL_CreateGPUBuffer(gpu(), &ici);
		SDL_GPUTransferBufferCreateInfo ixi = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = IRING_WORDS * 4 };
		iring_xfer = SDL_CreateGPUTransferBuffer(gpu(), &ixi);
		if (!iring || !iring_xfer) { if (plan.gpu) { free(check_pre); soft_fallback(d, "no index ring"); return; } indexed = 0, nrec = nidx, need_words = nrec * npa; }
	}
	uint32_t iwords = indexed ? (isize == 2 ? (nidx + 1) / 2 : nidx) : 0;   /* the index ring words this draw takes: 16-bit indices two to a word, every draw's region word-aligned */
	SDL_GPUBuffer *mapped_ibuf = 0;   /* v99 stage 1: verbatim GPU-fetch indices only */
	if (plan.gpu && (kind == GFX_PRIM_TRIANGLES || kind == GFX_PRIM_EDGES)) {
		uint32_t ibytes_exact = (uint32_t)isize * nidx;
		mapped_note_size(ibytes_exact);
		mapped_ibuf = mapped_index_get(d->indices, G(d->indices), ibytes_exact, isize);
		if (mapped_ibuf) iwords = 0;   /* no ring region, no per-frame index memcpy/upload */
	}
	SDL_GPUBuffer *mapped_vbuf = 0; uint32_t mapped_voffs[16] = {0};   /* v102 stage 2 */
	if (plan.gpu && plan.nst > 0 && plan.nst <= 16) {
		uint32_t srcs[16], bytess[16], strides[16], total = 0; int slots[16];
		for (int m = 0; m < plan.nst; m++) {
			srcs[m] = plan.st[m].src; bytess[m] = plan.st[m].bytes;
			slots[m] = plan.st[m].s; strides[m] = d->stride[plan.st[m].s];
			total += plan.st[m].bytes;
		}
		mapped_vbuf = mapped_vertex_get(plan.nst, srcs, bytess, slots, strides, total, mapped_voffs);
		if (mapped_vbuf) need_words = 0;   /* no ring region, no per-frame vertex memcpy/upload */
	}
	if (!plan.gpu) { uint32_t al = g_points_draw ? 6 * npa : npa; vring_pos = (vring_pos + al - 1) / al * al; }   /* records of this width start at a multiple of it (point sprites: of six of them, gl_VertexIndex % 6 is the corner) */
	/* the GPU may still read the ring's start: wait (once per wrap; the ring holds several frames) --
	 * after submitting the pending draws, whose records are where the ring ends (an idle wait doesn't
	 * cover work not yet submitted, and their batch's one upload must not span the wrap) */
	/* v103: one flush if either ring wraps (the dedup table resets with
	 * it), then the dedup decision, then the region waits for what this
	 * draw actually allocates. */
	int vwrap = vring_pos + need_words > VRING_WORDS;
	int iwrap = indexed && !mapped_ibuf && iring_pos + iwords > IRING_WORDS;
	if (vwrap || iwrap) {
		batch_flush("ring wrap");
		if (vwrap) { vring_pos = 0; vring_lap++; }
		if (iwrap) { iring_pos = 0; iring_lap++; }
		n_vring_wraps++;
	}
	int64_t dedup_voff[16]; for (int m = 0; m < 16; m++) dedup_voff[m] = -1;
	uint32_t dedup_vlo = ~0u; int64_t dedup_ioff = -1;
	if (plan.gpu && !mapped_vbuf && ring_dedup_on()) {
		const uint8_t *snap = (const uint8_t *)ring_map(vring_xfer, &vring_map);
		for (int m = 0; m < plan.nst && m < 16; m++) {
			if (plan.st[m].bytes < RING_DEDUP_VTX_MIN) continue;
			int64_t off = ring_dedup_lookup(0, plan.st[m].src, plan.st[m].bytes, 0, snap);
			if (off >= 0) {
				dedup_voff[m] = off;
				if ((uint32_t)off < dedup_vlo) dedup_vlo = (uint32_t)off;
				need_words -= (plan.st[m].bytes + 3) / 4 + 1;
			}
		}
	}
	if (plan.gpu && !mapped_ibuf && ring_dedup_on() &&
	    (kind == GFX_PRIM_TRIANGLES || kind == GFX_PRIM_EDGES) &&
	    (uint32_t)isize * nidx >= RING_DEDUP_IDX_MIN) {
		const uint8_t *snap = (const uint8_t *)ring_map(iring_xfer, &iring_map);
		dedup_ioff = ring_dedup_lookup(1, d->indices, (uint32_t)isize * nidx, isize, snap);
		if (dedup_ioff >= 0) iwords = 0;   /* reuse: no allocation, no memcpy */
	}
	ring_wait_region(0, vring_pos, need_words, vwrap);
	if (indexed && !mapped_ibuf) ring_wait_region(1, iring_pos, iwords, iwrap);
	uint64_t tm0 = us_now();
	uint32_t first_vertex = plan.gpu ? 0 : vring_pos / npa, *vmap = ring_map(vring_xfer, &vring_map) + vring_pos, *vp_out = vmap;
	t_map += us_now() - tm0;
	uint32_t iring_off = 0, vf_stream_w[16] = {0};   /* vf_stream_w: each stream copy's ring word offset (UsseDrawUniforms.stream) */
	uint32_t ibytes_range = 4 * iwords, vbytes_range = 0;   /* v103: upload/fence ranges (cover reused regions too) */
	if (plan.gpu) {
		uint32_t w = vring_pos;
		if (mapped_vbuf) { for (int m = 0; m < plan.nst; m++) vf_stream_w[plan.st[m].s] = mapped_voffs[plan.st[m].s]; }
		else for (int m = 0; m < plan.nst; m++) {
			if (m < 16 && dedup_voff[m] >= 0) { vf_stream_w[plan.st[m].s] = (uint32_t)dedup_voff[m] / 4; continue; }
			memcpy(vmap + (w - vring_pos), G(plan.st[m].src), plan.st[m].bytes);
			mapped_stats.memcpy_vertex += plan.st[m].bytes;
			vf_stream_w[plan.st[m].s] = w;
			if (plan.st[m].bytes >= RING_DEDUP_VTX_MIN)
				ring_dedup_put(&ring_dedup_tab, plan.st[m].src, plan.st[m].bytes, 0, 0, w * 4);
			w += (plan.st[m].bytes + 3) / 4 + 1;
		}
		if (!mapped_ibuf) {
			if (dedup_ioff >= 0) {
				iring_off = (uint32_t)dedup_ioff;
				ibytes_range = iring_pos * 4 - iring_off;   /* fence/upload span covers the reused region */
			} else {
				uint32_t *imap = ring_map(iring_xfer, &iring_map) + iring_pos;
				if (kind == GFX_PRIM_TRIANGLES || kind == GFX_PRIM_EDGES) {
					memcpy(imap, G(d->indices), (size_t)isize * nidx);
					mapped_stats.memcpy_index += (uint64_t)isize * nidx;
					if ((uint32_t)isize * nidx >= RING_DEDUP_IDX_MIN)
						ring_dedup_put(&ring_dedup_tab, d->indices, (uint32_t)isize * nidx, 1, isize, iring_pos * 4);
				}
				else { uint32_t *ip = imap; for (uint32_t t = 0; t < ntri; t++) { gfx_prim_tri(d->prim, t, pos); for (int k = 0; k < 3; k++) *ip++ = index_at(d, pos[k]); } mapped_stats.memcpy_index += 4ull * nidx; }
				ring_unmap(iring_xfer, &iring_map);
				iring_off = iring_pos * 4; iring_pos += iwords;
				ibytes_range = 4 * iwords;
			}
		}
	} else {
		GfxVertexPacker pk; gfx_vertex_packer_init(&pk, d, vl, (int)npa);
		if (indexed) {
			for (uint32_t v = lo; v <= hi; v++, vp_out += npa) gfx_vertex_pack(&pk, v, vp_out);
			uint32_t *imap = ring_map(iring_xfer, &iring_map) + iring_pos, *ip = imap;
			for (uint32_t t = 0; t < ntri; t++) { gfx_prim_tri(d->prim, t, pos); for (int k = 0; k < 3; k++) *ip++ = index_at(d, pos[k]) - lo; }
			ring_unmap(iring_xfer, &iring_map);
			iring_off = iring_pos * 4; iring_pos += iwords;
		} else if (g_points_draw) {   /* each point's record six times: the vertex shader takes its corner from gl_VertexIndex % 6 */
			for (uint32_t i = 0; i < d->count; i++) { gfx_vertex_pack(&pk, index_at(d, i), vp_out); for (int k = 1; k < 6; k++) memcpy(vp_out + (size_t)k * npa, vp_out, 4u * npa); vp_out += 6 * npa; }
		} else {
			for (uint32_t t = 0; t < ntri; t++) { gfx_prim_tri(d->prim, t, pos); for (int k = 0; k < 3; k++, vp_out += npa) gfx_vertex_pack(&pk, index_at(d, pos[k]), vp_out); }
		}
	}
	if (!plan.gpu) { mapped_stats.memcpy_vertex += 4ull * need_words; if (indexed) mapped_stats.memcpy_index += 4ull * nidx; }
	ring_unmap(vring_xfer, &vring_map);
	uint32_t vring_off = vring_pos * 4; vring_pos += need_words;
	/* v103: the draw's vertex range spans any reused stream too, so the
	 * batch upload and its fence cover it even if a later flush splits
	 * this draw from the first occurrence (LDST wrap). Normally the span
	 * is unchanged: the first occurrence already covers it. */
	if (dedup_vlo < vring_off) { vbytes_range = vring_off + need_words * 4 - dedup_vlo; vring_off = dedup_vlo; }
	else vbytes_range = need_words * 4;
	nverts = nidx;
	t_vfetch += us_now() - tv0; if (us_now() - tv0 > t_vfetch_max) t_vfetch_max = us_now() - tv0;


	/* the vertex records' bytes (160 words/vertex at most, matching usse_spirv.c's StorageBuffer layout) go up with the batch */
	uint64_t tvb0 = us_now();
	uint32_t vbytes = vbytes_range;

	/* the motion pass (mv_on): whether this draw takes part, decided before its windows go into the ring, the previous
	 * frame's SA of it (mv_match), and its previous windows (M2: mv_win_snap's), placed below beside this frame's */
	/* a deferred renderer's surfaces drawn after its lighting, on the lit image (Uncharted's windscreens: unblended, depth
	 * tested, no depth write; the shader writes the glass's whole colour) take part too, into the main target's vectors:
	 * without them FSR moved the glass with what's behind it, and the reactive mask then left it the raw jittered frame,
	 * which shimmered. A real depth comparison only (the motion pass tests "or equal"), and no full-screen quad (its zero
	 * motion would cover the scene's) */
	const int lit_after = (const void *)scene_entry == mv_lit && mv_lit != mv_main_entry && mv_lit_index >= 1 && mv_main_entry && d->count > 6
	                      && (d->depth_func == 1 || d->depth_func == 3 || d->depth_func == 4 || d->depth_func == 6);   /* (GXM LESS, LESS_EQUAL, GREATER, GREATER_EQUAL) */
	const int mv_want = mv_scene && (pipe->depth_write || lit_after) && pipe->has_depth && pipe->depth_ok && !fs->fzero && !g_points_draw && !(d->blend.present && (d->blend.color_func || d->blend.alpha_func));
	const uint32_t *mv_psa = 0; uint32_t mv_pwin[8][4]; int mv_npwin = 0; const uint8_t *mv_psrc[8];
	if (mv_want) {
		uint32_t csa[256]; for (int i = 0; i < 256; i++) csa[i] = vdraw.sa[i].u;
		mv_psa = mv_match(d, csa);
		for (int k = 0; mv_psa && k < vs->nldst && k < 8; k++) {   /* every window's snapshot, or none of them */
			mv_psrc[k] = mv_win_find(mv_cur ^ 1, mv_psa[vs->ldst_sa[k] & 255]);
			if (!mv_psrc[k]) { mv_npwin = 0; break; }
			mv_npwin++;
		}
	}
	/* the LDST windows (see usse_spirv.c's emit_ldst): USSE_LDST_WINDOW bytes of guest memory from
	 * each distinct pointer the vertex program's SA words hold, as storage buffer 1 */
	uint32_t win[8][4], win_cap[8] = {0}; int nwin = 0;
	for (int k = 0; k < vs->nldst; k++) {
		uint32_t b = vdraw.sa[vs->ldst_sa[k] & 255].u, j;
		for (j = 0; j < (uint32_t)nwin && win[j][0] != b; j++);
		if (!b || b > 0xFFFFFFFFu - USSE_LDST_WINDOW) continue;
		if (j < (uint32_t)nwin) { if (vs->ldst_extent[k] > win_cap[j]) win_cap[j] = vs->ldst_extent[k]; continue; }   /* same pointer, wider declaration wins */
		win[nwin][0] = b; win[nwin][1] = USSE_LDST_WINDOW; win[nwin][2] = (uint32_t)nwin * (USSE_LDST_WINDOW / 4); win[nwin][3] = 0; win_cap[nwin] = vs->ldst_extent[k]; nwin++;
		if (trace_sync()) fprintf(stderr, "gpu trace: draw %u LDST window %d: SA%d = %#x, first words %#x %#x %#x\n", n_gpu_draws, nwin - 1, vs->ldst_sa[k], b, RD32(b), RD32(b + 4), RD32(b + 8));
	}
	if (nwin || nldst_mem) {   /* each window into the LDST ring (guest memory as it is now: the batch's copy pass uploads it), or the one already there */
		if (!wring) {
			SDL_GPUBufferCreateInfo wci = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = WRING_WORDS * 4 };
			wring = SDL_CreateGPUBuffer(gpu(), &wci);
			SDL_GPUTransferBufferCreateInfo wxci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = WRING_WORDS * 4 };
			wring_xfer = SDL_CreateGPUTransferBuffer(gpu(), &wxci);
			if (!wring || !wring_xfer) { free(check_pre); soft_fallback(d, "no LDST window ring"); return; }
		}
		const uint32_t ww = USSE_LDST_WINDOW / 4;
		/* v7: each window's nonzero extent + hash first (ldst_window_prepare), so the ring
		 * allocation, copy and upload are the extent, not 64 KB; reuse is checked before the
		 * wrap decision because a wrap's lap change retires every cached window */
		uint32_t wext[8] = {0}, woff[8]; uint64_t wh0[8], wh1[8];
		uint32_t fext[8] = {0}, foff[8]; uint64_t fh0[8], fh1[8];
		uint32_t need = (uint32_t)mv_npwin * ww;
		for (int k = 0; k < nwin; k++) {
			ldst_window_prepare(win[k][0], win_cap[k], &wext[k], &wh0[k], &wh1[k]);
			woff[k] = ldst_window_reuse(win[k][0], wext[k], wh0[k], wh1[k]);
			if (woff[k] == ~0u) need += wext[k] / 4;
		}
		for (int k = 0; k < fs->nldst && k < 8; k++) if (ldst_mem[k]) {
			ldst_window_prepare(ldst_mem[k], fs->ldst_extent[k], &fext[k], &fh0[k], &fh1[k]);
			foff[k] = ldst_window_reuse(ldst_mem[k], fext[k], fh0[k], fh1[k]);
			if (foff[k] == ~0u) need += fext[k] / 4;
		}
		if (wring_pos + need > WRING_WORDS) {   /* (an empty batch doesn't flush: its ranges are of windows no recorded draw uses, and the lap change retires them from the reuse cache) */
			batch_flush("LDST ring wrap"); wring_pos = 0; wring_lap++; bw_lo = bwr_lo = ~0u; bw_hi = bwr_hi = 0; ring_wait_region(2, 0, need, 1);
			for (int k = 0; k < nwin; k++) woff[k] = ~0u;
			for (int k = 0; k < 8; k++) foff[k] = ~0u;
		}
		uint32_t *wmap = 0;
		for (int k = 0; k < nwin; k++) {
			uint32_t off = woff[k], ew = wext[k] / 4;
			if (off == ~0u) {
				ring_wait_region(2, wring_pos, ew, 0);
				if (!wmap) wmap = ring_map(wring_xfer, &wring_map);
				off = wring_pos; wring_pos += ew;
				ldst_window_placed(win[k][0], off, wmap + off, wext[k], wh0[k], wh1[k]);
				if (off < bw_lo) bw_lo = off; if (off + ew > bw_hi) bw_hi = off + ew;
			}
			if (off < bwr_lo) bwr_lo = off; if (off + ew > bwr_hi) bwr_hi = off + ew;
			win[k][1] = wext[k];   /* reads past the extent return 0: past the declared buffer (v9) or proven zeros (trim) */
			win[k][2] = off;   /* the window's word offset in storage buffer 1 */
		}
		for (int k = 0; k < fs->nldst && k < 8; k++) if (ldst_mem[k]) {
			uint32_t off = foff[k], ew = fext[k] / 4;
			if (off == ~0u) {
				ring_wait_region(2, wring_pos, ew, 0);
				if (!wmap) wmap = ring_map(wring_xfer, &wring_map);
				off = wring_pos; wring_pos += ew;
				ldst_window_placed(ldst_mem[k], off, wmap + off, fext[k], fh0[k], fh1[k]);
				if (off < bw_lo) bw_lo = off; if (off + ew > bw_hi) bw_hi = off + ew;
			}
			if (off < bwr_lo) bwr_lo = off; if (off + ew > bwr_hi) bwr_hi = off + ew;
			ldst_win[k][1] = fext[k];
			ldst_win[k][2] = off;
			if (trace_sync()) fprintf(stderr, "gpu trace: draw %u fragment LDST window %d: SA%d = %#x, ring word %#x\n", n_gpu_draws, k, fs->ldst_sa[k], ldst_mem[k], off);
		}
		for (int k = 0; k < mv_npwin; k++) {   /* the previous frame's windows (M2), never through the reuse cache: an address's contents of the previous frame */
			ring_wait_region(2, wring_pos, ww, 0);
			if (!wmap) wmap = ring_map(wring_xfer, &wring_map);
			const uint32_t off = wring_pos; wring_pos += ww;
			if (wmap) memcpy(wmap + off, mv_psrc[k], USSE_LDST_WINDOW);
			if (off < bw_lo) bw_lo = off; if (off + ww > bw_hi) bw_hi = off + ww;
			if (off < bwr_lo) bwr_lo = off; if (off + ww > bwr_hi) bwr_hi = off + ww;
			mv_pwin[k][0] = mv_psa[vs->ldst_sa[k] & 255]; mv_pwin[k][1] = USSE_LDST_WINDOW; mv_pwin[k][2] = off; mv_pwin[k][3] = 0;
		}
		if (mv_want) for (int k = 0; k < nwin; k++) mv_win_snap(win[k][0]);   /* (this frame's, for the next frame's pass) */
		if (wmap) ring_unmap(wring_xfer, &wring_map);
	}
	if (!nwin) mv_npwin = 0;   /* (no window placed: none of the previous frame's either) */
	t_vbuf += us_now() - tvb0;

	int debug_clear = 0; { static int dc = -1; if (dc < 0) dc = getenv("RECOMP_GPU_DEBUG_CLEAR") != 0; debug_clear = dc; }   /* TEMP diagnostic: clear to green, skip the draws */
	uint64_t tr0 = us_now();
	/* the surface's logical size, not its stride: a 960-wide display laid out 1024 wide spread every
	 * full-screen draw over 1024 columns (Shovel Knight's composite came out stretched by 1024/960) */
	uint32_t vw = scene_target.width && scene_target.width <= scene_entry->width ? scene_target.width : scene_entry->width;
	SDL_GPUViewport vp2;
	if (d->viewport_set && !d->viewport_disabled) {   /* sceGxmSetViewport: screen = offset + scale * ndc */
		vp2.w = 2.0f * d->vp_xscale; vp2.x = d->vp_xoff - d->vp_xscale;
		vp2.h = -2.0f * d->vp_yscale; vp2.y = d->vp_yoff + d->vp_yscale;
		vp2.min_depth = 0.0f; vp2.max_depth = 1.0f;   /* z is mapped in the vertex shader (zOffset + zScale * z/w): the depth range stays the full [0,1] */
	} else if (d->viewport_set && !g_points_draw) {   /* SCE_GXM_VIEWPORT_DISABLED: the position is the device position. The host
		 * clips to |x|,|y| <= w before its viewport, so the draw gets the whole target and the vertex epilogue maps pixels to NDC
		 * (viewport_z[2..3], gfx/viewport_map.h -- VPDIS-01: Toukiden's KTGL sprites, every one black in a 2x2 viewport before) */
		vp2 = (SDL_GPUViewport){ 0, 0, (float)vw, (float)scene_entry->height, 0.0f, 1.0f };
	} else if (d->viewport_set) {   /* DISABLED point sprites: clip position 1:1 as before (their corner offsets are in pixels) */
		vp2 = (SDL_GPUViewport){ -1.0f, -1.0f, 2.0f, 2.0f, 0.0f, 1.0f };
	} else vp2 = (SDL_GPUViewport){ 0, 0, (float)vw, (float)scene_entry->height, 0.0f, 1.0f };   /* never set: the old implicit full-target mapping */
	{ float kx = scale_f(scene_sx), ky = scale_f(scene_sy); vp2.x *= kx; vp2.y *= ky; vp2.w *= kx; vp2.h *= ky; }   /* render scale: the target's pixels are n x n (DISABLED's 1:1 device mapping too: (-n,-n,2n,2n) puts clip x at n*x) */
	/* sceGxmSetRegionClip: OUTSIDE scissors to the box (xMin/yMin/xMax/yMax inclusive, pixels);
	 * ALL already returned above; NONE (default, 0 -- an old capture too) leaves the full target */
	int sx0 = 0, sy0 = 0, sx1 = (int)vw, sy1 = (int)scene_entry->height;
	if (d->clip_mode == 0x80000000u) {
		if ((int)d->clip_xmin > sx0) sx0 = (int)d->clip_xmin;
		if ((int)d->clip_ymin > sy0) sy0 = (int)d->clip_ymin;
		if ((int)d->clip_xmax + 1 < sx1) sx1 = (int)d->clip_xmax + 1;
		if ((int)d->clip_ymax + 1 < sy1) sy1 = (int)d->clip_ymax + 1;
		if (sx1 < sx0) sx1 = sx0; if (sy1 < sy0) sy1 = sy0;
	}
	cur_wx0 = sx0; cur_wy0 = sy0; cur_wx1 = sx1; cur_wy1 = sy1;   /* (same_region_read, for the binds below) */
	cur_bounds_draw = d; cur_bounds_state = 0;
	SDL_GPUTextureSamplerBinding tsb[25]; int ntsb = 0;
	if (pipe->fetch && !scene_entry->fetch_copy) {   /* the framebuffer copy this draw's FRAGCOLOR reads (taken in its batch's copy pass) */
		SDL_GPUTextureCreateInfo fci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = kind_format(scene_entry->kind), .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (fetch_blit() ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0),
			.width = TSX(scene_entry, scene_entry->width), .height = TSY(scene_entry, scene_entry->height), .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		scene_entry->fetch_copy = SDL_CreateGPUTexture(gpu(), &fci);
		if (!scene_entry->fetch_copy) {   /* no framebuffer copy to bind: this draw on the software path (guest memory), scale steps down next scene */
			rscale_alloc_failed("FRAGCOLOR copy", TSX(scene_entry, scene_entry->width), TSY(scene_entry, scene_entry->height));
			free(check_pre); soft_fallback(d, "FRAGCOLOR copy allocation failed"); return;
		}
	}
	t_setup += us_now() - tr0;
	uint32_t srgb_dec = 0, srgb_enc = 0, rrep_units = 0;   /* tex_srgb masks; rrep_units: R32 RRR1 views (Senran v25) */
	memset(unit_sx, 0, sizeof unit_sx); memset(unit_sy, 0, sizeof unit_sy);
	uint32_t scaled_units = 0;             /* tex_srgb word 2: units bound to a texture at the render scale (a view, the target itself) -- snap_fetch */
	g_sprite_clamp = pipe->nsmp ? sprite_quad(d) : 0;
	if (pipe->nsmp || pipe->fetch) {
		for (int i = 0; i < pipe->nsmp; i++) {
			int unit = pipe->smp_units[i];
			bind_unit((unit >= 0 && unit < 16) ? &d->tex[unit] : 0, unit, &tsb[i], &srgb_dec, &srgb_enc, &scaled_units, &rrep_units, "fprog", d->fprog, i);
		}
		ntsb = pipe->nsmp;
		if (pipe->fetch && scene_entry->fetch_copy) {   /* the framebuffer copy, point-sampled, after the program's own textures */
			static SDL_GPUSampler *fetch_sampler;
			if (!fetch_sampler) { SDL_GPUSamplerCreateInfo ci = {0}; ci.min_filter = ci.mag_filter = SDL_GPU_FILTER_NEAREST; ci.address_mode_u = ci.address_mode_v = ci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE; fetch_sampler = SDL_CreateGPUSampler(gpu(), &ci); }
			tsb[ntsb].texture = scene_entry->fetch_copy; tsb[ntsb].sampler = fetch_sampler; ntsb++;
		}
	}

	g_sprite_clamp = 0;
	if (fs->pcf_unit >= 0 && fs->pcf_unit < 16 && d->tex[fs->pcf_unit].data) {
		/* Senran v112: learn the shadow surface from every receiver bind;
		 * Shadow Off binds white (far depth = lit) on that unit instead */
		shadow_learn(d->tex[fs->pcf_unit].data, d->tex[fs->pcf_unit].width, d->tex[fs->pcf_unit].height);
		if (shadow_mode() == SHADOW_OFF) {
			for (int i = 0; i < pipe->nsmp && i < ntsb; i++) if (pipe->smp_units[i] == fs->pcf_unit) {
				SDL_GPUTexture *white = white_texture();
				if (white) { tsb[i].texture = white; fx_stats.shadow_white_binds++; }
				rrep_units &= ~(1u << fs->pcf_unit);
				scaled_units &= ~(1u << fs->pcf_unit);
			}
		}
	}
	SDL_GPUTextureSamplerBinding vtsb[16]; uint32_t v_srgb_dec = 0, v_srgb_enc = 0, v_scaled = 0, v_rrep = 0;
	for (int i = 0; i < vs->nsmp && i < 16; i++) {
		int unit = vs->smp_units[i];
		bind_unit((unit >= 0 && unit < 16) ? &d->vtex[unit] : 0, unit, &vtsb[i], &v_srgb_dec, &v_srgb_enc, &v_scaled, &v_rrep, "vprog", d->vprog, i);
	}

	for (int k = 0; !fs->frag_ldst_storage && k < fs->nldst && k < 8 && ntsb < 25; k++) { tsb[ntsb].texture = ldst_te[k] ? ldst_te[k]->color : dummy_texture(); tsb[ntsb].sampler = nearest_sampler(); ntsb++; }   /* target-backed LDST images, after the samplers and framebuffer copy */

	/* record the draw (see "the draw batch"): binding its textures above may have flushed the draws
	 * before it (a re-upload) or put a view pass after them; a FRAGCOLOR draw gets its framebuffer
	 * copy, taken between the render pass of the draws before it and its own */
	uint64_t trc0 = us_now();
	int ds_clear = scene_target.depth && scene_first_draw && !(scene_target.ds_data && scene_target.ds_force_load);
	if (batch.n && (batch.color != scene_entry->color || batch.depth != (scene_target.depth ? scene_entry->depth : 0))) batch_flush("attachments changed");   /* not expected inside a scene; kept so a batch never mixes them */
	int fetch_ev = -1;   /* this draw's copy event (narrowed to its extent below, once b->hud is known) */
	if (pipe->fetch && scene_entry->fetch_copy) {   /* (fetch mode 1) only the draw's scissor rectangle can be read: Unit 13's half-res particle draws copy a quarter of the target */
		int cw = scaled_coord(sx1, scene_sx) - scaled_coord(sx0, scene_sx), ch = scaled_coord(sy1, scene_sy) - scaled_coord(sy0, scene_sy);
		if (cw > 0 && ch > 0) {
			BatchEvent *e = batch_event(); e->fetch = 1; e->src = scene_entry->color; e->dst = scene_entry->fetch_copy; e->x = (uint32_t)scaled_coord(sx0, scene_sx); e->y = (uint32_t)scaled_coord(sy0, scene_sy); e->w = (uint32_t)cw; e->h = (uint32_t)ch;
			e->dst_w = TSX(scene_entry, scene_entry->width); e->dst_h = TSY(scene_entry, scene_entry->height);   /* v86 */
			n_batch_fetch++; fetch_ev = batch.nev - 1; v88c[V88_FETCH_REQ]++;   /* v88 log-only */
		}
	}
	{ float rt, rv;   /* (FSR's opaque-only image: before the first draw after the main scene's opaque ones, once a frame) */
	  if (fsr_on() && fsr_reactive(&rt, &rv) && fsr_opaque_frame != mv_qframe + 1 && (((const void *)scene_entry == mv_main_entry && mv_lit == mv_main_entry && !mv_want && scene_entry->mv_frame == mv_qframe + 1 && scene_entry->mv_n)
	      || ((const void *)scene_entry == mv_lit && mv_lit != mv_main_entry && mv_lit_index >= 1 && !mv_want)) && fsr_opaque_for(scene_entry)) {
		BatchEvent *ev = batch_event(); ev->src = scene_entry->color; ev->dst = fsr_opaque; ev->w = TSX(scene_entry, scene_entry->width); ev->h = TSY(scene_entry, scene_entry->height); ev->dst_w = ev->w; ev->dst_h = ev->h;   /* v86 */
		fsr_opaque_frame = mv_qframe + 1;
	  } }
	BatchDraw *b = batch_add();
	if (batch.n == 1) {
		batch.color = scene_entry->color; batch.base = scene_target.data; batch.depth = scene_target.depth ? scene_entry->depth : 0; batch.debug_clear = debug_clear;
		batch.gw = scene_entry->width; batch.gh = scene_entry->height; batch.vw = scene_target.width; batch.vh = scene_target.height;   /* v117 gw=stride (1024), vw=visible (960) */ batch.gsx = (uint8_t)scene_sx; batch.gsy = (uint8_t)scene_sy; batch.gkind = (uint8_t)scene_entry->kind;   /* (the flush's mix groups) */
		batch.presented = scene_hud; batch.movie = hud_movie_native;   /* v116 sub3d gates, at the batch's first draw */
		/* an old capture (ds_data 0) clears to 1.0/0, as before */
		batch.clear_ds = ds_clear; batch.clear_z = scene_target.ds_data ? scene_target.ds_background_depth : 1.0f; batch.clear_s = scene_target.ds_data ? scene_target.ds_background_stencil : 0;
	}
	b->pipe = pipe; b->stencil_ref = d->stencil_ref; b->indexed = indexed; b->nsbuf = vs->nldst || vs_layout_uniform() ? 2 : 1; b->ntsb = ntsb; b->qslot = -1;
	{ uint64_t th0 = record_stats_on() ? us_now() : 0;   /* vc203: hud_classify was the unattributed record tail */
	  b->hud = scene_hud && d->viewport_set && !d->viewport_disabled && vp2.w > 0 && hud_classify(d, b->hud_b, &b->hud_large);   /* the HUD at its native shape (hud_layout, at the flush) */
	  if (th0) rec_stats.t_hud += us_now() - th0; }
	b->hud_native = b->hud && hud_native_decide(d, b->hud_b, b->hud_large);   /* v79: only HP/compass (gameplay) / all 2D (title) narrow */
	if (sub3d_mode() != SUB3D_OFF) {   /* vc217: classification only when Render 3D is on; batch_add defaults the slot to SUB3D_UI. Toggling on mid-batch leaves stale UI classes -> draws_3d < 60 -> whole-batch fallback, visual exact, feature starts next batch. Toggling off: decide reads the live mode and returns OFF at once. */
	     /* v116 sub3d classification (sub3d.h), recorded once here where
	     * every input is at hand; the flush only counts and routes */
		Sub3dDraw sd; memset(&sd, 0, sizeof sd);
		sd.depth_write = d->depth_write; sd.depth_func = d->depth_func;
		sd.stencil_ops = pipe->stencil_func != 7 || pipe->stencil_fail || pipe->depth_fail || pipe->depth_pass
		              || (pipe->two_sided_stencil && (pipe->back_stencil_func != 7 || pipe->back_stencil_fail || pipe->back_depth_fail || pipe->back_depth_pass));
		sd.stencil_writes = (pipe->stencil_fail || pipe->depth_fail || pipe->depth_pass)
		              || (pipe->two_sided_stencil && (pipe->back_stencil_fail || pipe->back_depth_fail || pipe->back_depth_pass));
		sd.vis_query = d->vis_addr != 0;
		sd.points = g_points_draw;
		sd.viewport_disabled = d->viewport_set && d->viewport_disabled;
		sd.fetch_copy = fetch_ev >= 0 || pipe->fetch;
		sd.blend_bad = d->blend.present && (d->blend.color_func > 1 || d->blend.alpha_func > 1);
		sd.hud = b->hud;
		for (int i = 0; i < ntsb && !sd.binds_scene; i++)
			sd.binds_scene = tsb[i].texture == scene_entry->color || tsb[i].texture == scene_entry->depth
			              || (scene_entry->fetch_copy && tsb[i].texture == scene_entry->fetch_copy);
		for (int i = 0; i < vs->nsmp && i < 16 && !sd.binds_scene; i++)
			sd.binds_scene = vtsb[i].texture == scene_entry->color || vtsb[i].texture == scene_entry->depth;
		b->sub3d = (uint8_t)sub3d_classify(&sd); b->sub3d_why = (uint8_t)sub3d_block_reason(&sd);
	}
	/* UI gate at the tag site: HUD-classified or depth-ALWAYS
	 * draws (menu pantai panel/portrait, pause panel, dialogue)
	 * are never mob/fx and must not poison a segment into
	 * fallback via HALF_B_HUD. They render in place at
	 * full resolution, exactly as without the half layers. */
	if (half_ui_excluded(b->hud, d->depth_func)) {
		mob_kind = 0; fx_candidate = 0;
	}
	if (mob_kind || fx_candidate) {   /* vc217 reduced-layer tag + blockers (half_layer.h) */
		b->half = mob_kind ? HALF_MOB : HALF_FX;
		b->fx_parity = (uint8_t)fx_parity;
		b->mob_pct = mob_kind ? (uint8_t)mob_res_pct() : 0;   /* recorded pct: flush sizes/scales by this, not a later slider move */
		int block = 0;
		if (pipe->stencil_func != 7 || pipe->stencil_fail || pipe->depth_fail || pipe->depth_pass
		    || (pipe->two_sided_stencil && (pipe->back_stencil_func != 7 || pipe->back_stencil_fail || pipe->back_depth_fail || pipe->back_depth_pass))) block |= HALF_B_STENCIL;
		if (fetch_ev >= 0 || pipe->fetch) block |= HALF_B_FETCH;
		if (d->vis_addr) block |= HALF_B_VIS;
		if (b->hud) block |= HALF_B_HUD;
		if (d->viewport_set && d->viewport_disabled) block |= HALF_B_VP;
		if (d->fp_disabled || pipe->fp_disabled) block |= HALF_B_FP;
		for (int i = 0; i < ntsb; i++)
			if (tsb[i].texture == scene_entry->color || tsb[i].texture == scene_entry->depth
			    || (scene_entry->fetch_copy && tsb[i].texture == scene_entry->fetch_copy)) block |= HALF_B_BINDS;
		for (int i = 0; i < vs->nsmp && i < 16; i++)
			if (vtsb[i].texture == scene_entry->color || vtsb[i].texture == scene_entry->depth) block |= HALF_B_BINDS;
		if (b->half == HALF_MOB) {
			if (g_points_draw) block |= HALF_B_POINTS;
			if (!d->depth_write || !half_depth_dir(d->depth_func)) block |= HALF_B_DEPTH;
			if (fs->fzero) block |= HALF_B_BLEND;
			/* alpha-over accepted (half_layer.h): the EN00 outline is
			 * SRC_ALPHA/ONE_MINUS_SRC_ALPHA, identity-only blocked
			 * every mob segment in vc217 (census blockbits 0x80) */
			else if (!half_mob_blend_ok(d->blend.present, d->blend.color_func,
			                            d->blend.alpha_func, d->blend.color_src,
			                            d->blend.color_dst, d->blend.alpha_src,
			                            d->blend.alpha_dst))
				block |= HALF_B_BLEND;
		} else {
			if (fs->fzero == USSE_FB_LERP_ALL) block |= HALF_B_BLEND;   /* second alpha draw, depth EQUAL */
			else if (!fs->fzero && d->blend.present) {
				if ((d->blend.mask & 0xf) != 0xf) block |= HALF_B_BLEND;
				if (d->blend.color_func > 1 || d->blend.alpha_func > 1) block |= HALF_B_BLEND;
				if (d->blend.color_func == 1 && (d->blend.color_src > 5 || d->blend.color_dst >= 6)) block |= HALF_B_BLEND;
				if (d->blend.alpha_func == 1 && (d->blend.alpha_src > 5 || d->blend.alpha_dst >= 6)) block |= HALF_B_BLEND;
			}
		}
		b->half_block = (uint16_t)block;
		/* Vc231 flicker: a blocked fx draw is not tagged.
		 * Tagged, it poisoned its whole segment into
		 * sequence-parity thinning (skill/cutin flicker,
		 * log kedip: blockbits 0x80, thinned 24.5/fr,
		 * layer 0.12 groups/fr). Untagged it renders in
		 * place at scene scale in original order, never
		 * thinned; the eligible remainder of the segment
		 * can still use the 0.5x layer. Mob tags keep
		 * their blockers (segment gate + census). */
		if (b->half == HALF_FX && !half_fx_tag_ok(block)) {
			b->half = HALF_NONE;
			b->fx_parity = 0;
			half_stats.fx_blocked_untagged++;
		}
	}
	hud_frame_note(d, b->hud);
	if (b->hud) { disp_note(DISP_HUD); batch.nhud++; }
	b->mv = 0;
	TargetEntry *mvt = lit_after ? (TargetEntry *)mv_main_entry : scene_entry;   /* (whose motion target: the main target's for a deferred renderer's later surfaces) */
	if (mv_want && !b->hud && mv_target(mvt) && TSX(mvt, mvt->width) == TSX(scene_entry, scene_entry->width) && TSY(mvt, mvt->height) == TSY(scene_entry, scene_entry->height)) {
		b->mv = 1; batch.mv = mvt->mv;   /* drawn again in the motion pass (mv_on) */
		{ const SDL_GPUCompareOp op = conv_cmp(pipe->depth_func); if (op == SDL_GPU_COMPAREOP_GREATER || op == SDL_GPU_COMPAREOP_GREATER_OR_EQUAL) mv_votes_inv++; else if (op == SDL_GPU_COMPAREOP_LESS || op == SDL_GPU_COMPAREOP_LESS_OR_EQUAL) mv_votes_fwd++; }
		if ((const void *)scene_entry == mv_main_entry) { if (mv_psa) fsr_matched++; else fsr_unmatched++; }   /* (FSR's cut test) */
		if (mvt->mv_frame != mv_qframe + 1) { mvt->mv_frame = mv_qframe + 1; mvt->mv_n = 0; batch.mv_clear = 1; }   /* (its first this frame: the pass clears) */
		if (!lit_after && ++scene_entry->mv_n > mv_best_n) { mv_best_n = scene_entry->mv_n; mv_best = scene_entry; mv_best_depth = scene_depth_entry; }
	}
	if (mv_scene_log() && ((const void *)scene_entry == mv_main_entry || (const void *)scene_entry == mv_lit) && mv_scene_nd < (int)sizeof mv_scene_draws - 1) {
		/* O opaque with motion, A additive (ONE, ONE), T alpha (SRC_ALPHA, 1 - SRC_ALPHA), B other blending, f blends in the shader (FRAGCOLOR), w writes depth, n neither */
		const int bl = d->blend.present && (d->blend.color_func || d->blend.alpha_func);
		const char c = b->mv ? 'O' : bl && d->blend.color_src == 1 && d->blend.color_dst == 1 ? 'A' : bl && d->blend.color_src == 4 && d->blend.color_dst == 5 ? 'T' : bl ? 'B' : pipe->fetch ? 'f' : d->depth_write ? 'w' : 'n';
		if ((const void *)scene_entry == mv_lit && mv_lit != mv_main_entry && mv_scene_nd < 80)
			fprintf(stderr, "    mv scenes: lit draw %d %c: blend %d/%d,%d depth func %u write %d, %u indices, prim %u, viewport %s\n", mv_scene_nd, c, d->blend.color_func, d->blend.color_src, d->blend.color_dst,
			        d->depth_func, d->depth_write, d->count, d->prim, d->viewport_disabled ? "off" : "on");
		mv_scene_draws[mv_scene_nd++] = c;
	}
	if (fetch_ev >= 0 && !b->hud) fetch_narrow(d, vs, &batch.ev[fetch_ev], vw, sx0, sy0, sx1, sy1);
	b->vp = vp2; b->sc = (SDL_Rect){ scaled_coord(sx0, scene_sx), scaled_coord(sy0, scene_sy), scaled_coord(sx1, scene_sx) - scaled_coord(sx0, scene_sx), scaled_coord(sy1, scene_sy) - scaled_coord(sy0, scene_sy) };
	if (mv_jit_scene && !b->hud) { b->vp.x += mv_jx; b->vp.y += mv_jy; mv_jit_draws++; }   /* (M3 jitter: the motion pass draws with the same viewport, its depth test agrees) */
	else if (!b->hud && composite_mesh(d, pipe)) { float jx, jy; mv_jitter(mv_qframe, &jx, &jy); b->vp.x += jx; b->vp.y += jy; mv_jit_draws++; }
	{ uint64_t tb0 = record_stats_on() ? us_now() : 0;	/* Senran v13: the overdraw counter and the mixed-resolution candidate test (mix_group at the
		 * flush). Only a blended (or FRAGCOLOR-blend, fs->fzero) draw of a presented scene at render
		 * scale > 1 with a real viewport is even measured, and only while the mixed layer or the
		 * counter is on -- off, this is two getenv-cached tests. The candidate rules are strict,
		 * because the delta composite is only exact for src-dependent ADD blending over a seeded
		 * layer: w == 1 at every sampled vertex (a 2D quad; gfx_draw_clip_bounds, cached), area over
		 * a quarter of the screen or a quad of at most 6 indices (combo lettering, animated 2D
		 * textures), depth ALWAYS without write, stencil a no-op, full colour mask, no framebuffer
		 * fetch/copy, no fragment LDST (its addressing is in scene texels), no visibility query, not
		 * a HUD/motion/point draw, an 8-bit (or sRGB) scene, and no sampler bound to the scene's own
		 * colour/depth/fetch copy. Dst factors 6..9 read the destination; v35 accepts them for Pintar
		 * (error stays ~(scene-seed) high-frequency, see blend_ok below). */
		const int blended = (d->blend.present && (d->blend.color_func || d->blend.alpha_func)) || fs->fzero;
		/* Senran v81: the layer only helps when it is below the scene scale.
		 * Pintar at render 1x (effect 1x = scene 1x) therefore measures
		 * nothing and routes nothing -- no gain, by construction; Lowest's
		 * effect 0.5x under a 1x scene is the genuine reduction. */
		const float eff_scale = effect_scale();
		const float scene_max_scale = scale_f(scene_sx > scene_sy ? scene_sx : scene_sy);
		const int layer_wanted = effect_layer_on() && eff_scale < scene_max_scale - 0.001f;
		/* Senran v20: alpha-scissor measurement also runs on non-presented (offscreen
		 * effect) scenes; mixed-resolution candidacy below stays presented-scene only. */
		if (blended && (scene_hud || alpha_scissor_on()) && d->viewport_set && !d->viewport_disabled && (layer_wanted || overdraw_on() || alpha_scissor_on()) && (alpha_scissor_on() || layer_wanted || (rscale > RSCALE_Q_1 && (scene_sx > RSCALE_Q_1 || scene_sy > RSCALE_Q_1)))) {
			/* Senran v69: in Penuh (mixed layer and overdraw counter both off)
			 * the bounds below can only set the alpha-scissor box, and only for
			 * a strict candidate passing scissor_ok. v68 record stats showed
			 * bounds at 16.8 of 18.2 ms record time in burn seconds: the CPU
			 * vertex-program run (16 sampled vertices, cache key over SA+PA
			 * words) was paid for every blended draw, including depth-tested
			 * burn particles whose bounds are then discarded. Apply every
			 * cheap candidate/scissor gate first (all but w_ok/area_ok, which
			 * need the bounds) and skip the run when the box cannot be set.
			 * Mixed/overdraw keep the exact old path (counters/candidacy). */
			int bounds_wanted = 1;
			/* v81: the v69 cheap prefilter also guards the effect layer --
			 * bounds (CPU vertex run) only for draws passing every cheap
			 * candidate gate, so burn particles never pay it again. The
			 * overdraw counter keeps the old full measurement. */
			if (!overdraw_on()) {
				bounds_wanted = scene_hud && !debug_clear && !g_points_draw && !b->mv
				        && !d->vis_addr && !d->fp_disabled && (scene_entry->kind == TK_U8 || scene_entry->kind == TK_U8S)
				        && (!d->blend.present || (d->blend.mask & 0xf) == 0xf)
				        && d->depth_func == 7 && !d->depth_write
				        && d->stencil_func == 7 && !d->stencil_fail && !d->depth_fail && !d->depth_pass
				        && (!d->two_sided_stencil || (d->back_stencil_func == 7 && !d->back_stencil_fail && !d->back_depth_fail && !d->back_depth_pass))
				        && fetch_ev < 0 && !pipe->fetch && !fs->fetch && !fs->nldst && !vs->nldst && !snap_mask && !scaled_units;
				if (bounds_wanted && d->blend.present) {   /* blend_ok (+ scissor_ok dst gate when no layer) */
					const int dst_max = layer_wanted ? 9 : 5;   /* v35: dst 6..9 accepted for the delta layer only */
					bounds_wanted = d->blend.color_func <= 1 && d->blend.alpha_func <= 1
					        && (d->blend.color_func != 1 || (d->blend.color_src <= 5 && d->blend.color_dst <= dst_max))
					        && (d->blend.alpha_func != 1 || (d->blend.alpha_src <= 5 && d->blend.alpha_dst <= dst_max));
				}
				if (bounds_wanted) for (int k = 0; k < ntsb; k++)
					if (tsb[k].texture == scene_entry->color || tsb[k].texture == scene_entry->depth || (scene_entry->fetch_copy && tsb[k].texture == scene_entry->fetch_copy)) bounds_wanted = 0;
			}
			/* v156 G85 efficiency: at scene 1x + effect 0.5x a mix group needs sum/box>=4
			 * (saving 0.75sum vs 2*cost 3box) -- HUD/2D groups practically never pass,
			 * yet every depth-ALWAYS blended draw paid the CPU bounds run. Only quad
			 * draws (count<=6, the fullscreen-stack case that could pass) are measured;
			 * the rest draw in-scene exactly as before (visual unchanged, counter proves
			 * the skipped bounds). Depth-tested battle effects were never candidates
			 * (no depth attachment in the delta layer); Reduced whole-fallback is their path,
			 * sub3d is the depth-attached sub-1x layer. Pintar only engages render>1x. */
			if (bounds_wanted && layer_wanted && !overdraw_on() && !alpha_scissor_on()
			    && scene_max_scale <= 1.001f && eff_scale < 0.999f && d->count > 6) {
				bounds_wanted = 0; od_stats.bounds_skipped_1x++;
			}
			float bb[6];
			if (bounds_wanted && gfx_draw_clip_bounds(d, 16, bb)) {
				const float x0 = fmaxf(bb[0], -1.0f), x1 = fminf(bb[1], 1.0f), y0 = fmaxf(bb[2], -1.0f), y1 = fminf(bb[3], 1.0f);
				const float area = x1 > x0 && y1 > y0 ? (x1 - x0) * 0.5f * (y1 - y0) * 0.5f : 0.0f;   /* fullscreen-equivalents */
				if (area > 0) { od_stats.blended_draws++; od_stats.blended_area += area; }
				int blend_ok = 1, blend_why = 0;   /* 1 func, 2 src, 3 dst (Senran v35 counters) */
				if (d->blend.present) {
					if (d->blend.color_func > 1 || d->blend.alpha_func > 1) { blend_ok = 0; blend_why = 1; }   /* SUBTRACT/MIN/MAX: no delta */
					/* Senran v35: dst factors 6..9 (DST_COLOR/1-DST_COLOR/DST_ALPHA/1-DST_ALPHA)
					 * accepted for the opt-in Pintar delta layer: the factor is evaluated from the
					 * seed in the 1x layer and from the real texel in the scene, so the composite
					 * error stays ~(scene-seed) high-frequency -- the same class Pintar already
					 * accepts for alpha blending. This was the gate rejecting all 52 blended title
					 * draws (13.5 screens/frame, candidate 0.00 in every log). Src stays <=5 and
					 * saturate 10/11 stays rejected (conv_factor maps it to ONE, unfaithful).
					 * Senran v36: that acceptance is for the Pintar delta layer only. The
					 * alpha-scissor box below also runs in Penuh (RECOMP_ALPHA_SCISSOR), and
					 * v35 let dst 6..9 draws take the scissor there too -- a hidden Penuh
					 * delta. scissor_ok restores the pre-v35 gate (dst factor must not read
					 * the destination) for the box when the mixed layer is off; candidacy
					 * (cand, counters) still accepts dst 6..9 for Pintar. */
					if (blend_ok && d->blend.color_func == 1 && d->blend.color_src > 5) { blend_ok = 0; blend_why = 2; }
					if (blend_ok && d->blend.alpha_func == 1 && d->blend.alpha_src > 5) { blend_ok = 0; blend_why = 2; }
					if (blend_ok && d->blend.color_func == 1 && d->blend.color_dst > 9) { blend_ok = 0; blend_why = 3; }
					if (blend_ok && d->blend.alpha_func == 1 && d->blend.alpha_dst > 9) { blend_ok = 0; blend_why = 3; }
				}
				const int dst_reads = d->blend.present && ((d->blend.color_func == 1 && d->blend.color_dst >= 6 && d->blend.color_dst <= 9)
				                                        || (d->blend.alpha_func == 1 && d->blend.alpha_dst >= 6 && d->blend.alpha_dst <= 9));
				const int scissor_ok = blend_ok && !dst_reads;   /* Senran v36: pre-v35 scissor gate */
				/* Senran v14: HUD draws are candidates too (hud_layout recomputes mix_box
				 * after its viewport transform; in native aspect hud_classify never fires,
				 * so v13's !b->hud only killed Hor+ -- and the area rule killed the rest:
				 * device HUD draws average 0.035 screen with >6 indices, so 0.25 rejected
				 * ~57% of them outright). Area floor 0.02; the flush's profitability test
				 * is what keeps sparse groups from costing more than they save. Depth
				 * stays ALWAYS-only: the delta layer has no depth attachment, and a
				 * depth-tested quad drawn there would show through occluders -- not exact,
				 * so rej_depth counts those instead of loosening the rule. */
				const int depth_ok = d->depth_func == 7 && !d->depth_write
				        && d->stencil_func == 7 && !d->stencil_fail && !d->depth_fail && !d->depth_pass
				        && (!d->two_sided_stencil || (d->back_stencil_func == 7 && !d->back_stencil_fail && !d->back_depth_fail && !d->back_depth_pass));
				const int fetch_ok = fetch_ev < 0 && !pipe->fetch && !fs->fetch && !fs->nldst && !vs->nldst && !snap_mask && !scaled_units;   /* v21: vertex LDST (skinned bones) -- bounds cache key has no bones, stale box cuts the mesh */
				const int w_ok = bb[4] > 0.999f && bb[5] < 1.001f;
				const int area_ok = area > 0.02f || d->count <= 6;
				int cand = scene_hud && blend_ok && depth_ok && fetch_ok && w_ok && area_ok && !debug_clear && !g_points_draw && !b->mv
				        && !d->vis_addr && !d->fp_disabled && (scene_entry->kind == TK_U8 || scene_entry->kind == TK_U8S)
				        && (!d->blend.present || (d->blend.mask & 0xf) == 0xf);
				if (!cand && area > 0) {   /* first failing rule only, so the counts add up */
					if (!blend_ok) { od_stats.rej_blend++; if (blend_why == 1) od_stats.rej_blend_func++; else if (blend_why == 2) od_stats.rej_blend_src++; else if (blend_why == 3) od_stats.rej_blend_dst++; }
					else if (!depth_ok) od_stats.rej_depth++;
					else if (!fetch_ok) od_stats.rej_fetch++;
					else if (!w_ok) od_stats.rej_w++;
					else if (!area_ok) od_stats.rej_area++;
					else od_stats.rej_other++;
				}
				if (cand) for (int k = 0; k < ntsb; k++)   /* (the local bindings: b->tsb is filled below) */
					if (tsb[k].texture == scene_entry->color || tsb[k].texture == scene_entry->depth || (scene_entry->fetch_copy && tsb[k].texture == scene_entry->fetch_copy)) cand = 0;
				/* Senran v20 (GPU spike, choice 1 completed): the exact quad-bbox scissor
				 * also applies to blended draws that are NOT mixed-resolution candidates
				 * (depth-tested skill effects, fetch draws): no fragment exists outside
				 * the quad's extent, so scissoring to it is exact whatever the depth/
				 * fetch/blend rules say. Only the scissor box is set, never mix=1. */
				if (cand && (layer_wanted || scissor_ok)) {   /* v21: v20 non-candidate expansion reverted -- device v20 fragmented 3D/menu (rectangular cutouts); only strict 2D candidates get a box. v36: in Penuh the box additionally needs the pre-v35 dst gate (scissor_ok) */
					SDL_Rect box;
					if (d->count <= 16) {   /* every vertex sampled: the bounds are the draw's exact extent */
						const float px0 = b->vp.x + (bb[0] + 1.0f) * 0.5f * b->vp.w, px1 = b->vp.x + (bb[1] + 1.0f) * 0.5f * b->vp.w;
						const float py0 = b->vp.y + (1.0f - bb[3]) * 0.5f * b->vp.h, py1 = b->vp.y + (1.0f - bb[2]) * 0.5f * b->vp.h;
						box.x = (int)floorf(fminf(px0, px1)); box.y = (int)floorf(fminf(py0, py1));
						box.w = (int)ceilf(fmaxf(px0, px1)) - box.x; box.h = (int)ceilf(fmaxf(py0, py1)) - box.y;
					} else box = b->sc;   /* sampled bounds could understate the extent: the scissor is the safe box */
					if (box.x < b->sc.x) { box.w -= b->sc.x - box.x; box.x = b->sc.x; }
					if (box.y < b->sc.y) { box.h -= b->sc.y - box.y; box.y = b->sc.y; }
					if (box.x + box.w > b->sc.x + b->sc.w) box.w = b->sc.x + b->sc.w - box.x;
					if (box.y + box.h > b->sc.y + b->sc.h) box.h = b->sc.y + b->sc.h - box.y;
					if (box.w > 0 && box.h > 0) {
						if (cand) { od_stats.cand_draws++; od_stats.cand_area += area; if (b->hud) od_stats.cand_hud++; }
						b->mix_box = box; b->mix_area = area; if (cand && layer_wanted) b->mix = 1;
					}
				}
			}
		}
	if (tb0) rec_stats.t_bounds += us_now() - tb0; }
	b->vring_off = vring_off; b->vbytes = vbytes; b->iring_off = iring_off; b->ibuf = mapped_ibuf; b->vbuf = mapped_vbuf; b->nidx = nverts; b->first_vertex = first_vertex; b->isize = isize; b->ibytes = ibytes_range;
	b->wring = nwin > 0; b->fwring = fs->nldst > 0;
	memcpy(b->tsb, tsb, (size_t)ntsb * sizeof tsb[0]);
	b->nvtsb = vs->nsmp < 16 ? vs->nsmp : 16; memcpy(b->vtsb, vtsb, (size_t)b->nvtsb * sizeof vtsb[0]);
	{ uint64_t tu0 = record_stats_on() ? us_now() : 0;	/* the SA words plus the viewport z mapping (see emit_vert_epilogue); the fragment stage's block has the same shape */
		memcpy(b->vu.sa, vdraw.sa, sizeof b->vu.sa); memcpy(b->fu.sa, fdraw.sa, sizeof b->fu.sa);
		memset(b->vu.vfetch, 0, sizeof b->vu.vfetch); memset(b->vu.stream, 0, sizeof b->vu.stream); memset(b->fu.vfetch, 0, sizeof b->fu.vfetch); memset(b->fu.stream, 0, sizeof b->fu.stream);   /* (before the point sprites' size and flip below: cleared after them, both were zeroed since 7b823b5) */
		b->vu.vfetch[3] = 0x3f800000u;   /* the fetch prologue's opaque 0 and 1.0f in .z/.w (emit_vertex_fetch; every draw, harmless for the rest) */
		int vz_on = d->viewport_set && !d->viewport_disabled;
		b->vu.viewport_z[0] = b->fu.viewport_z[0] = vz_on ? d->vp_zoff : 0.0f; b->vu.viewport_z[1] = b->fu.viewport_z[1] = vz_on ? d->vp_zscale : 1.0f;
		b->vu.viewport_z[2] = b->vu.viewport_z[3] = b->fu.viewport_z[2] = b->fu.viewport_z[3] = 0;
		if (d->viewport_set && d->viewport_disabled && !g_points_draw) vp_disabled_factors((float)vw, (float)scene_entry->height, &b->vu.viewport_z[2], &b->vu.viewport_z[3]);   /* (VPDIS-01: pixels -> NDC in the vertex epilogue; 0 for every other draw) */
		if (g_points_draw) {   /* point sprites: half a target pixel in NDC per axis, signed for the screen's directions (gfx_soft.c's render_points_interp) */
			float kx, ky; int ydown, xleft = 0;
			if (d->viewport_set && d->viewport_disabled) { kx = ky = 1; ydown = 1; }
			else if (d->viewport_set) { kx = fabsf(d->vp_xscale); ky = fabsf(d->vp_yscale); ydown = d->vp_yscale > 0; xleft = d->vp_xscale < 0; }
			else { kx = scene_target.width * 0.5f; ky = scene_target.height * 0.5f; ydown = 0; }
			if (!(kx > 0)) kx = 1;
			if (!(ky > 0)) ky = 1;
			b->vu.viewport_z[2] = 0.5f * (xleft ? -1.0f : 1.0f) / kx; b->vu.viewport_z[3] = 0.5f * (ydown ? 1.0f : -1.0f) / ky;
			float size = d->point_line_width ? (float)d->point_line_width : 1.0f, flip = d->polygon_mode == 2 ? 1.0f : 0.0f;   /* POINT_10UV */
			memcpy(&b->vu.vfetch[0], &size, 4); memcpy(&b->vu.vfetch[1], &flip, 4);
		}
		memset(b->vu.win, 0, sizeof b->vu.win); memset(b->fu.win, 0, sizeof b->fu.win); memcpy(b->vu.win, win, (size_t)nwin * sizeof win[0]);
		if (fs->nldst) memcpy(b->fu.win, ldst_win, (size_t)(fs->nldst < 8 ? fs->nldst : 8) * sizeof ldst_win[0]);   /* the fragment LDST targets (emit_ldst_target) */
		b->fu.tex_srgb[0] = srgb_dec; b->fu.tex_srgb[1] = srgb_enc; b->fu.tex_srgb[2] = scaled_units; memset(b->fu.tex_rrep, 0, sizeof b->fu.tex_rrep); b->fu.tex_rrep[0] = rrep_units;
		for (int u = 0; u < 16; u++) {   /* each unit's texture LOD bias (usse_spirv.c sample_lod) */
			b->fu.lod_bias[u] = d->tex[u].data ? GFX_TEX_LOD_BIAS(d->tex[u].format) : 0.0f;
			b->vu.lod_bias[u] = d->vtex[u].data ? GFX_TEX_LOD_BIAS(d->vtex[u].format) : 0.0f;
		}
		b->vu.tex_srgb[0] = v_srgb_dec; b->vu.tex_srgb[1] = v_srgb_enc; b->vu.tex_srgb[2] = v_scaled; memset(b->vu.tex_rrep, 0, sizeof b->vu.tex_rrep); b->vu.tex_rrep[0] = v_rrep;   /* the vertex stage's own units */ b->vu.tex_srgb[3] = b->fu.tex_srgb[3] = snap_scale(snap_mask);   /* snap_fetch: x | y << 16, the snapped target's scale */
		/* the GPU-side fetch's lowest index and each stream copy's ring word offset (emit_vertex_fetch); zeros for the packer's records (cleared above) */
		if (canon_vary_on()) { b->fu.vfetch[2] = usse_spirv_vary_ncomp(vl, 0); b->fu.vfetch[3] = usse_spirv_vary_ncomp(vl, 1); }   /* (the vertex program's component counts: canonical varyings) */
		{ static int slog = -1; if (slog < 0) { const char *e = getenv("RECOMP_SHADOW_LOG"); slog = e && *e && *e != '0'; }
		  if (slog && fs->pcf_unit >= 0 && fs->pcf_unit < 16) {   /* Senran v9/v10 shadow diagnostics: once per program, and again when how its shadow map resolves changes (guest memory -> depth view is the v10 fix landing) */
		    static struct { uint32_t hash, dbest_fmt; int result; } seen[64]; static int nseen;
		    const int u = fs->pcf_unit; int known = 0;
		    for (int i = 0; i < nseen; i++) if (seen[i].hash == fs->hash && seen[i].result == unit_bind_info[u].result && seen[i].dbest_fmt == unit_bind_info[u].dbest_fmt) known = 1;
		    if (!known && nseen < 64) { seen[nseen].hash = fs->hash; seen[nseen].result = unit_bind_info[u].result; seen[nseen].dbest_fmt = unit_bind_info[u].dbest_fmt; nseen++;
		      static const char *const rname[] = { "guest", "exact-target", "colour-view", "depth-view", "dummy" };
		      fprintf(stderr, "    shadow: prog %#x hash %08x unit %d pcf_taps %d shadow_filter %d tex %ux%u fmt %#x blend %d/%d target_kind %d bind %s tex.data %#x u_mode %d v_mode %d filter %d/%d dbest_fmt %#x view_mode %d\n",
		              fs->addr, fs->hash, u, fs->pcf, shadow_filter_want(), d->tex[u].width, d->tex[u].height,
		              d->tex[u].format, d->blend.present ? d->blend.color_func : -1, d->blend.present ? d->blend.alpha_func : -1, scene_entry->kind,
		              rname[unit_bind_info[u].result], unit_bind_info[u].data, unit_bind_info[u].um, unit_bind_info[u].vm,
		              unit_bind_info[u].mnf, unit_bind_info[u].mgf, unit_bind_info[u].dbest_fmt, unit_bind_info[u].view_mode); } } }
		if (fs->pcf && d->tex[fs->pcf_unit].width && d->tex[fs->pcf_unit].height) {   /* filtered shadows: the grid step in UV (usse_spirv_set_pcf), in the shadow map's 1x texels */
			float texels = shadow_filter_want() >= 2 ? 2.0f : 1.0f, su = texels / d->tex[fs->pcf_unit].width, sv = texels / d->tex[fs->pcf_unit].height;
			memcpy(&b->fu.vfetch[0], &su, 4); memcpy(&b->fu.vfetch[1], &sv, 4);
		}
		if (plan.gpu) { b->vu.vfetch[0] = lo; b->vu.vfetch[1] = (uint32_t)plan.nst;   /* (point sprites never fetch on the GPU: vf_plan) */ for (int m = 0; m < plan.nst; m++) { b->vu.stream[plan.st[m].s][0] = vf_stream_w[plan.st[m].s]; b->vu.stream[plan.st[m].s][1] = d->stride[plan.st[m].s]; } }
	if (tu0) rec_stats.t_uniform += us_now() - tu0; }
	if (b->mv) {   /* the motion pass's vertex shader (the program's motion variant) and the draw's SA of the previous frame */
		g_motion_draw = 1; ShaderEntry *mvs = g_points_draw ? 0 : get_shader(d->vprog, vp, 0, vl, 0, vsa_for_smp, -1, vcube_mask, 0, plan.gpu ? &plan.vf : 0, plan.hash); g_motion_draw = 0;
		if (mvs) {
			pipe->mv_vse = mvs; b->pvu = b->vu;
			if (mv_psa) memcpy(b->pvu.sa, mv_psa, sizeof b->pvu.sa);
			if (vs->nldst) {   /* LDST windows: the previous frame's (M2), else this frame's pointers and windows (no pose motion) */
				mv_windowed++;
				if (mv_npwin) { memset(b->pvu.win, 0, sizeof b->pvu.win); memcpy(b->pvu.win, mv_pwin, (size_t)mv_npwin * sizeof mv_pwin[0]); mv_posed++; }
				else for (int i = 0; i < vs->nldst && i < 8; i++) { int w = vs->ldst_sa[i]; if (w >= 0 && w < 256) b->pvu.sa[w] = b->vu.sa[w]; }
			}
		} else b->mv = 0;
	}
	if (fs->fzero == USSE_FB_LERP_ALL && (!d->blend.present || (d->blend.mask & 1))) {
		/* LERP_ALL's alpha: the draw above left K * the target's alpha (ZERO / ONE_MINUS_SRC_ALPHA, its alpha out 1 - K);
		 * the same draw again adds X's alpha (the ADD variant outputs X; ONE / ONE), alpha only, no depth or stencil write,
		 * depth EQUAL where the first wrote it. (Two triangles of one draw over a pixel: their alpha as K1 K2 a + X1 + X2
		 * where the Vita has K2 (K1 a + X1) + X2 -- the copy path had its own form of that.) */
		GfxDraw d2 = *d; d2.blend.present = 1; d2.blend.mask = 1; d2.blend.color_func = d2.blend.alpha_func = 0;
		if (d2.depth_write) { d2.depth_write = 0; d2.depth_func = 2; }
		g_fzero_draw = USSE_FB_ADD;
		ShaderEntry *fs2 = get_shader(d->fprog, fp, vp, vl, fl, sa_for_smp, scene_entry->kind, cube_mask, snap_mask, 0, 0);
		g_fzero_draw = 0;
		if (fs2 && (shader_pending(fs2) || fs2->ok)) {
			if (shader_pending(fs2) && !gpu_overlap()) build_wait(&fs2->pending);
			PipeEntry *p2 = get_pipeline(&d2, vs, fs2, scene_target.depth != 0, scene_entry->kind, ds_depth_ok, ds_stencil_ok, cull_sdl, -1, 0);
			if (p2 && pipeline_pending(p2) && !gpu_overlap()) build_wait(&p2->pending);
			if (p2 && (pipeline_pending(p2) || p2->pipe)) {
				int bi = (int)(b - batch.d); BatchDraw *b2 = batch_add(); b = &batch.d[bi];
				*b2 = *b; b2->pipe = p2; b2->mv = 0; b2->qslot = -1; b2->half_block |= HALF_B_BLEND; if (b2->half == HALF_FX) { b2->half = HALF_NONE; b2->fx_parity = 0; } if (b2->hud) batch.nhud++;   /* vc217/vc231: alpha second draw never enters half layer and never poisons/thins with its segment */
			}
		}
	}
	if (d->vis_addr) vis_query_add(d, vs, scene_target.depth != 0, scene_entry->kind, ds_depth_ok, ds_stencil_ok, cull_sdl);
	/* what the draw writes, as views and the guest-memory syncs see it: the colour target always;
	 * the depth/stencil surface only when the pipeline can change it (a depth or stencil write, or
	 * the scene's first batch clearing it), and its depth plane (what its X8U24 view reads) only on
	 * a depth write or clear -- a bump per draw made Unit 13's lighting pass, which samples its own
	 * depth while each light's stencil volume writes stencil with depth writes off, rebuild that view,
	 * and so flush the batch, before every draw */
	scene_entry->gpu_dirty = 1; scene_entry->gen = ++write_clock; scene_first_draw = 0;
	if (scene_depth_entry && scene_target.depth) {
		int fst = d->stencil_func != 7 || d->stencil_fail || d->depth_fail || d->depth_pass;
		int bst = d->two_sided_stencil && (d->back_stencil_func != 7 || d->back_stencil_fail || d->back_depth_fail || d->back_depth_pass);
		int st_writes = (fst && (d->stencil_fail || d->depth_fail || d->depth_pass))
		             || (bst && (d->back_stencil_fail || d->back_depth_fail || d->back_depth_pass));
		int zwrites = ds_clear || (ds_depth_ok && d->depth_write);
		int writes = zwrites || (ds_stencil_ok && d->stencil_wmask && st_writes);
		scene_depth_entry->gpu_newer = 1;
		if (writes) scene_depth_entry->gen = ++write_clock;
		if (zwrites) scene_depth_entry->zgen = scene_depth_entry->gen;
	}
	{ uint64_t trc1 = us_now(); t_pass += trc1 - trc0; if (record_stats_on()) { rec_stats.t_record += trc1 - trc0; rec_stats.draws++; } }
	if (check_pre) batch_flush("RECOMP_GFX_CHECK");   /* the check reads this draw's own result */
	else {   /* Senran v11 early partial flush, RECOMP_EARLY_FLUSH_DRAWS=n (default 0 = off):
		* submit a long scene in pieces so the GPU starts while the CPU records the rest
		* (the v10 drop starved it: busy 19.3 ms, 23%, nothing in flight). Draw order and
		* attachments are unchanged -- mid-scene flushes already happen at ring wraps --
		* but each split costs a colour/depth store+load on a tile GPU and breaks FRAGCOLOR
		* copy coalescing across the boundary, so it stays opt-in until measured on device.
		* Never split a batch holding HUD draws (hud_layout groups them at the flush),
		* a motion batch, or a debug-clear batch. */
		static int early_flush = -1;
		if (early_flush < 0) { const char *e = getenv("RECOMP_EARLY_FLUSH_DRAWS"); early_flush = e && *e ? atoi(e) : 0; if (early_flush < 0) early_flush = 0; }
		if (early_flush && batch.n >= early_flush && !batch.nhud && !batch.mv && !batch.debug_clear
		    && !(batch.n && batch.d[batch.n - 1].mix && batch.n < early_flush * 4))   /* Senran v13: hold the flush while a mix group is open (capped, so an all-candidate scene still submits) */
			batch_flush("early partial");
	}
	t_total += us_now() - td0 - (t_flush - tf0);   /* the flushes inside this draw counted themselves */

	if (check_pre) { gfx_check_draw(d, scene_entry, scene_target.depth != 0, check_pre, check_pre_bytes); free(check_pre); }
}

/* ---------------------------------------------------------------- GPU timing (RECOMP_GPU_FENCE_STATS=1)
 * How long the GPU itself takes per presented frame. The host never waits for the GPU at present (the
 * game sees its kick complete at once), so frame times and the render thread's host time say nothing
 * about GPU execution. On: after every scene submit (batch_flush), at every present and (Senran v11)
 * after every window submit an empty command buffer goes in with a fence, "a mark". The queue runs in
 * order, so a mark's completion is the completion of everything submitted before it. A polling thread
 * (100 us, little cores) stamps each mark's completion; the GPU's own time between marks is
 * busy_i = done_i - max(done_{i-1}, submit_i) (nothing of mark i's work can start before it was
 * submitted), attributed to mark i's kind: scene (the game's draws), present (readbacks and the
 * like submitted at present), window (the post FXAA/CAS + overlay + swapchain blit -- in v9 this
 * segment was unmeasured, so its cost hid inside the frame). One stderr line a second: busy
 * ms/frame by kind, utilisation, the present mark's submit->done latency (how far the GPU runs
 * behind the game), frames/marks in flight at present, and the scene submits' spread within a
 * frame plus the first-submit lag after the previous present (how late/bursty the CPU feeds the
 * GPU -- the v10 drop was GPU starvation, busy 19.3 ms at 23% with nothing in flight).
 * RECOMP_GPU_FENCE_TRACE=1 prints every mark: in a replay (gfxreplay calls
 * gfx_gpu_fence_stats_finish) scene mark k is scene k, so the per-scene GPU cost of a captured
 * frame. Off, nothing here runs and no command buffer is added. */
#include <pthread.h>
enum { FM_SCENE = 0, FM_PRESENT = 1, FM_WINDOW = 2 };
typedef struct { SDL_GPUFence *f; uint64_t submit, done; int state, kind; uint64_t frame; char tag[320]; } FenceMark;   /* state 0 free, 1 pending, 2 done; tag: what the command buffer before this mark held (batch_flush), frame: gpu_frame_no at submit -- both for RECOMP_GPU_FENCE_TRACE */
#define NFM 1024
static FenceMark fm[NFM]; static int fm_w, fm_r;   /* ring: written at fm_w, folded from fm_r, both in submit order */
static pthread_mutex_t fm_m = PTHREAD_MUTEX_INITIALIZER;
/* Senran v14 (HUD cost): the marks exist for the HUD's GPU % row (and the 1 s log). With the HUD
 * off, or its GPU row off, overlay.cpp clears fence_wanted and no empty command buffer is submitted
 * per scene/present/window at all -- fence stats must not tax a player who isn't looking at them.
 * RECOMP_GPU_FENCE_STATS=0 still kills them outright; =1 with the HUD GPU row on is the old path. */
static volatile int fence_wanted = 1;
void gfx_gpu_fence_set_wanted(int on) {
	int was = __atomic_exchange_n(&fence_wanted, on ? 1 : 0, __ATOMIC_RELAXED);
	if (was != (on ? 1 : 0)) fprintf(stderr, "    gpu fence stats %s (HUD GPU row %s)\n", on ? "on" : "off", on ? "shown" : "hidden");
}
static int fence_stats_on(void) { static int v = -1; if (v < 0) v = recomp_fence_stats_env_on(getenv("RECOMP_GPU_FENCE_STATS")); return v && __atomic_load_n(&fence_wanted, __ATOMIC_RELAXED); }
static void *fm_poll(void *arg) {
	(void)arg; thread_place_little("fence poll");
	for (;;) {
		pthread_mutex_lock(&fm_m);
		int pending = 0;
		for (int i = fm_r; i != fm_w; i = (i + 1) % NFM) if (fm[i].state == 1 && fm[i].f) { pending = 1; if (SDL_QueryGPUFence(gpu(), fm[i].f)) { fm[i].done = recomp_fence_now_us(plat_now_us); fm[i].state = 2; } }
		pthread_mutex_unlock(&fm_m);
		usleep(pending ? 100 : 5000);   /* idle (HUD off / between frames): don't wake a little core 10k times a second */
	}
	return 0;
}
static struct {
	uint64_t last_done, last_report;
	uint64_t acc_busy[3], frame_acc, max_frame, acc_lat, max_lat;
	uint64_t acc_inflight, max_inflight, acc_marks_inflight;
	uint64_t frame_first_scene, frame_last_scene, prev_present_submit;   /* submit-side, per frame */
	uint64_t acc_spread, max_spread, acc_first_lag;
	uint32_t nframes, nmarks, npresent, nkind[3], nspread;
} fmst;
static uint64_t fm_hud_busy_us;   /* the last report's busy us/frame, for the HUD (0: none yet) */
double gfx_gpu_fence_busy_ms(void) {   /* overlay.cpp's GPU row; -1 while fence stats give nothing */
	uint64_t v = __atomic_load_n(&fm_hud_busy_us, __ATOMIC_RELAXED);
	return v ? v / 1e3 : -1;
}
static void fence_mark(int kind) {
	static int started; if (!started) { started = 1; pthread_t t; pthread_create(&t, 0, fm_poll, 0); pthread_detach(t); }
	pthread_mutex_lock(&fm_m);
	/* fold the completed marks, in submit order, stopping at the first still pending (completion order is submission order) */
	while (fm_r != fm_w && fm[fm_r].state == 2) {
		FenceMark *e = &fm[fm_r];
		uint64_t start = fmst.last_done > e->submit ? fmst.last_done : e->submit, busy = e->done > start ? e->done - start : 0;
		uint64_t idle = fmst.last_done && e->submit > fmst.last_done ? e->submit - fmst.last_done : 0;   /* the GPU had nothing queued between the previous mark's completion and this one's submit */
		if (e->done > fmst.last_done) fmst.last_done = e->done;
		fmst.acc_busy[e->kind] += busy; fmst.nkind[e->kind]++; fmst.nmarks++;
		if (e->kind != FM_WINDOW) fmst.frame_acc += busy;   /* the window segment belongs to no game frame's scene total; reported per mark */
		{ static int tr = -1; if (tr < 0) { const char *te = getenv("RECOMP_GPU_FENCE_TRACE"); tr = te && *te && *te != '0'; }
		  if (tr) fprintf(stderr, "    gpu fence mark %u (%s): busy %.2f ms, submit->done %.2f ms, idle before %.2f ms [f%llu %s]\n", fmst.nmarks,
		                  e->kind == FM_PRESENT ? "present" : e->kind == FM_WINDOW ? "window" : "scene",
		                  busy / 1e3, (e->done - e->submit) / 1e3, idle / 1e3, (unsigned long long)e->frame, e->tag); }
		if (e->kind == FM_PRESENT) { uint64_t lat = e->done - e->submit; fmst.acc_lat += lat; if (lat > fmst.max_lat) fmst.max_lat = lat; if (fmst.frame_acc > fmst.max_frame) fmst.max_frame = fmst.frame_acc; fmst.frame_acc = 0; fmst.nframes++; }
		SDL_ReleaseGPUFence(gpu(), e->f); e->f = 0; e->state = 0;
		fm_r = (fm_r + 1) % NFM;
	}
	if (kind == FM_PRESENT) {
		uint32_t inflight = 0, marks = 0;
		for (int i = fm_r; i != fm_w; i = (i + 1) % NFM) { marks++; if (fm[i].kind == FM_PRESENT) inflight++; }
		fmst.acc_inflight += inflight; if (inflight > fmst.max_inflight) fmst.max_inflight = inflight;
		fmst.acc_marks_inflight += marks; fmst.npresent++;
	}
	if ((fm_w + 1) % NFM != fm_r) {
		FenceMark *e = &fm[fm_w];
		SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu());
		if (cmd) {
			e->f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd); e->submit = recomp_fence_now_us(plat_now_us); e->kind = kind; e->state = e->f ? 1 : 0; e->frame = gpu_frame_no;
			memcpy(e->tag, kind == FM_PRESENT ? "present" : kind == FM_WINDOW ? "window post+overlay" : fm_tag, sizeof e->tag);
			if (e->f) {
				fm_w = (fm_w + 1) % NFM;
				if (kind == FM_SCENE) {
					if (!fmst.frame_first_scene) fmst.frame_first_scene = e->submit;
					fmst.frame_last_scene = e->submit;
				} else if (kind == FM_PRESENT) {
					if (fmst.frame_first_scene) {
						uint64_t spread = fmst.frame_last_scene - fmst.frame_first_scene;
						fmst.acc_spread += spread; if (spread > fmst.max_spread) fmst.max_spread = spread;
						if (fmst.prev_present_submit && fmst.frame_first_scene > fmst.prev_present_submit)
							fmst.acc_first_lag += fmst.frame_first_scene - fmst.prev_present_submit;
						fmst.nspread++;
						fmst.frame_first_scene = fmst.frame_last_scene = 0;
					}
					fmst.prev_present_submit = e->submit;
				}
			}
		}
	}
	pthread_mutex_unlock(&fm_m);
}
/* Senran v11: window.c calls this right after submitting the swapchain command buffer (post
 * FXAA/CAS + overlay), still under the gfx lock, so the window segment is measured apart from
 * the scenes. Mailbox present does not hold the queue for vsync; under FIFO the segment can
 * include present pacing -- the present mode is in the log beside it. */
void gfx_gpu_fence_window_mark(void) { if (fence_stats_on() && gpu()) fence_mark(FM_WINDOW); }
static void fence_stats_report(const char *why) {
	uint64_t now = recomp_fence_now_us(plat_now_us); if (!fmst.last_report) fmst.last_report = now;
	const uint64_t busy_all = fmst.acc_busy[0] + fmst.acc_busy[1] + fmst.acc_busy[2];
	const double per_frame = fmst.nframes ? 1.0 / fmst.nframes : 0;
	fprintf(stderr, "    gpu fence (%s): %u frames done, gpu busy %.1f ms/frame (scene %.1f + present %.1f + window %.1f/mark %.1f/frame, max frame %.1f), %.0f%% of %.2f s busy (%u marks: %u scene %u present %u window), present submit->done latency avg %.1f ms (max %.1f), frames in flight at present avg %.2f (max %llu), marks in flight avg %.2f, scene submit spread avg %.1f ms (max %.1f), first-submit lag avg %.1f ms, view dst R32 %u RGBA32F %u\n",
	        why, fmst.nframes,
	        fmst.nframes ? busy_all / 1e3 * per_frame : busy_all / 1e3,
	        fmst.acc_busy[FM_SCENE] / 1e3 * per_frame, fmst.acc_busy[FM_PRESENT] / 1e3 * per_frame,
	        fmst.nkind[FM_WINDOW] ? fmst.acc_busy[FM_WINDOW] / 1e3 / fmst.nkind[FM_WINDOW] : 0.0,
	        fmst.acc_busy[FM_WINDOW] / 1e3 * per_frame, fmst.max_frame / 1e3,
	        now > fmst.last_report ? 100.0 * busy_all / (double)(now - fmst.last_report) : 0.0, (now - fmst.last_report) / 1e6,
	        fmst.nmarks, fmst.nkind[FM_SCENE], fmst.nkind[FM_PRESENT], fmst.nkind[FM_WINDOW],
	        fmst.nframes ? fmst.acc_lat / 1e3 * per_frame : 0.0, fmst.max_lat / 1e3,
	        fmst.npresent ? (double)fmst.acc_inflight / fmst.npresent : 0.0, (unsigned long long)fmst.max_inflight,
	        fmst.npresent ? (double)fmst.acc_marks_inflight / fmst.npresent : 0.0,
	        fmst.nspread ? fmst.acc_spread / 1e3 / fmst.nspread : 0.0, fmst.max_spread / 1e3,
	        fmst.nspread ? fmst.acc_first_lag / 1e3 / fmst.nspread : 0.0, n_view_r32, n_view_rgba32);
	if (fmst.nframes) __atomic_store_n(&fm_hud_busy_us, busy_all / fmst.nframes, __ATOMIC_RELAXED);
	fmst.last_report = now;
	fmst.acc_busy[0] = fmst.acc_busy[1] = fmst.acc_busy[2] = fmst.max_frame = fmst.acc_lat = fmst.max_lat = 0;
	fmst.acc_inflight = fmst.max_inflight = fmst.acc_marks_inflight = 0;
	fmst.acc_spread = fmst.max_spread = fmst.acc_first_lag = 0;
	fmst.nframes = fmst.nmarks = fmst.npresent = fmst.nspread = 0;
	fmst.nkind[0] = fmst.nkind[1] = fmst.nkind[2] = 0;
}
static void fence_stats_present(void) {
	fence_mark(FM_PRESENT);
	uint64_t now = recomp_fence_now_us(plat_now_us); if (!fmst.last_report) fmst.last_report = now;
	if (now - fmst.last_report >= 1000000) fence_stats_report("1 s");
}
/* a replay (gfxreplay.c): wait for every mark, then report what the GPU took for the frame(s) drawn */
void gfx_gpu_fence_stats_finish(void) {
	if (!fence_stats_on() || !gpu()) return;
	fence_mark(FM_PRESENT);   /* (a present mark after everything: the last frame's total lands) */
	for (int k = 0; k < 20000; k++) { int pending = 0; pthread_mutex_lock(&fm_m); for (int i = fm_r; i != fm_w; i = (i + 1) % NFM) if (fm[i].state == 1) pending = 1; pthread_mutex_unlock(&fm_m); if (!pending) break; usleep(500); }
	fence_mark(FM_SCENE); fence_stats_report("finish");
}

/* a render scale change (F2), between frames: every target goes to guest memory at the old scale and
 * every GPU surface is dropped -- targets come back from guest memory at the new one; depth/stencil
 * surfaces start over (a scene that force-loads one this frame preloads it from guest memory, which
 * the GPU never wrote: one frame's depth may be wrong) */
static void apply_render_scale(int n) {
	bind_serial++;   /* vc215-fix: tabel target/depth dibuang total di bawah */
	batch_flush("render scale change"); readbacks_complete(0, ~0u);
	for (int i = 0; i < ntargets; i++) { TargetEntry *e = &targets[i]; if (e->gpu_dirty) { sync_why = "(render scale change)"; target_download_to_guest(e); } target_release(e); }
	ntargets = 0;
	target_release(&scratch_entry); memset(&scratch_entry, 0, sizeof scratch_entry);
	for (int i = 0; i < MAXDEPTHG; i++) {
		DepthEntry *d = &depthsg[i];
		if (d->tex) SDL_ReleaseGPUTexture(gpu(), d->tex); if (d->pre_z) SDL_ReleaseGPUTexture(gpu(), d->pre_z); if (d->pre_s) SDL_ReleaseGPUTexture(gpu(), d->pre_s);
		memset(d, 0, sizeof *d);
	}
	for (int i = 0; i < nviews; i++) {
		TexEntry *v = &views[i];
		if (v->tex) SDL_ReleaseGPUTexture(gpu(), v->tex);
		for (int a = 0; a < 4; a++) for (int b = 0; b < 2; b++) for (int c = 0; c < 3; c++) for (int d = 0; d < 3; d++) if (v->samp[a][b][c][d]) SDL_ReleaseGPUSampler(gpu(), v->samp[a][b][c][d]);
		memset(v, 0, sizeof *v);
	}
	nviews = 0;
	scene_entry = 0; scene_depth_entry = 0;
	rscale = n; rscale_x = want_rscale_x(n); metrics_set_render_scale(scale_f(n));
	settings_set_float("render_scale", scale_f(n)); settings_save();   /* F2 / the menu: kept for the next run (1.5 survives) */
	render_scale_log("");
}
/* ---- F5's frame history (RECOMP_FRAME_HISTORY=n presents, default 180 with a window: 3 s at 60 fps, 0 off). A flicker of a frame or two
 * (Killzone's HUD, 2026-10-25) is over before F12's capture starts: the capture caught the frame after it. So the last n
 * presented frames are kept, small, on the GPU (one blit each, 480 pixels wide), with what drew into each displayed buffer
 * (disp_note), and F5 (window.c) writes them out: a line a frame to the log, the pictures to captures/f5_<frame>/. Few draws in
 * a flickered frame = the game didn't draw it; the same count = this renderer lost it. */
#define HIST_MAX 256
#define HIST_W 480u
typedef struct { uint64_t frame; uint32_t base, n[4]; uint8_t from_gpu, img, nsc; SceneRec sc[SCENE_RECS]; } HistRec;
static HistRec hist[HIST_MAX]; static uint32_t hist_head;   /* presents recorded; the newest in slot (hist_head - 1) % hist_len() */
static SDL_GPUTexture *hist_tex[HIST_MAX]; static uint32_t hist_w, hist_h;
static int hist_save_mark;   /* an F5 waiting for the next present (its mark number) */
static uint32_t hist_len(void) {
	static int v = -1;
	if (v < 0) { extern int window_active(void); const char *e = getenv("RECOMP_FRAME_HISTORY"); v = e ? atoi(e) : window_active() ? 180 : 0; v = v < 0 ? 0 : v > HIST_MAX ? HIST_MAX : v; }
	return (uint32_t)v;
}
void gfx_gpu_history_save(int mark) { __atomic_store_n(&hist_save_mark, mark, __ATOMIC_RELEASE); }   /* (window.c's F5: any thread) */
static void hist_record(uint32_t base, TargetEntry *e, uint32_t w, uint32_t h, int from_gpu) {
	extern uint64_t display_frames(void);
	uint32_t n[4] = {0};
	for (int i = 0; i < 4; i++) if (disp_count[i].base == base) { memcpy(n, disp_count[i].n, sizeof n); memset(disp_count[i].n, 0, sizeof disp_count[i].n); }
	{	/* RECOMP_FRAME_HISTORY_LOG=1: every present's line as it happens (a headless run's whole record, no F5 needed) */
		static int log = -1; if (log < 0) log = getenv("RECOMP_FRAME_HISTORY_LOG") != 0;
		if (log) fprintf(stderr, "  present frame %llu: buffer %#x, %u draws into it (%u HUD, %u skipped while building, %u on the software path)\n", (unsigned long long)display_frames(), base, n[DISP_DRAWS], n[DISP_HUD], n[DISP_SKIPPED], n[DISP_SOFT]);
	}
	const uint32_t len = hist_len(); if (!len) return;
	const uint32_t slot = hist_head++ % len; HistRec *r = &hist[slot];
	memset(r, 0, sizeof *r); r->frame = display_frames(); r->base = base; r->from_gpu = (uint8_t)from_gpu; memcpy(r->n, n, sizeof r->n);
	r->nsc = (uint8_t)scene_nrecs; memcpy(r->sc, scene_recs, sizeof r->sc); scene_nrecs = 0;
	if (!e || !e->color || e->cpu_dirty || !w || !h) return;   /* (guest memory newer than the texture: no picture) */
	const uint32_t hw = HIST_W, hh = (uint32_t)((uint64_t)HIST_W * h / w) ? (uint32_t)((uint64_t)HIST_W * h / w) : 1u;
	if (hw != hist_w || hh != hist_h) {   /* the frame's shape changed (aspect ratio, render scale): a new ring */
		for (uint32_t i = 0; i < HIST_MAX; i++) { if (hist_tex[i]) { batch_retire(hist_tex[i], "frame history resized"); SDL_ReleaseGPUTexture(gpu(), hist_tex[i]); hist_tex[i] = 0; } hist[i].img = 0; }
		hist_w = hw; hist_h = hh;
	}
	if (!hist_tex[slot]) {
		SDL_GPUTextureCreateInfo ci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
			.width = hw, .height = hh, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		hist_tex[slot] = SDL_CreateGPUTexture(gpu(), &ci);
	}
	SDL_GPUCommandBuffer *cmd = hist_tex[slot] ? SDL_AcquireGPUCommandBuffer(gpu()) : 0;
	if (!cmd) return;
	SDL_GPUBlitInfo b = { .source = { .texture = e->color, .w = w, .h = h }, .destination = { .texture = hist_tex[slot], .w = hw, .h = hh }, .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_LINEAR };
	SDL_BlitGPUTexture(cmd, &b); SDL_SubmitGPUCommandBuffer(cmd);
	r->img = 1;
}
typedef struct { char dir[64]; uint32_t w, h, n; uint64_t frame[HIST_MAX]; uint8_t *px; } HistWrite;
static void *hist_write(void *arg) {   /* (a thread of its own: 180 PNGs, the size a bug report can carry) */
	HistWrite *j = arg; const size_t one = 4u * j->w * j->h;
	for (uint32_t k = 0; k < j->n; k++) {
		char path[128]; snprintf(path, sizeof path, "%s/%llu.png", j->dir, (unsigned long long)j->frame[k]);
		/* bytes R, G, B, A; the target's alpha isn't the picture's (XBGR: ignored, so no frame saves see-through) */
		SDL_Surface *s = SDL_CreateSurfaceFrom((int)j->w, (int)j->h, SDL_PIXELFORMAT_XBGR8888, j->px + one * k, (int)(4 * j->w));
		if (s) { SDL_SavePNG(s, path); SDL_DestroySurface(s); }
	}
	{	/* and the session's log as it stands (vitarecomp's tee of stderr, beside the game): only the last two are kept, and the
		 * moment's context went with the next runs (Killzone's Botzone melee freeze, 2026-11-01) */
		char to[160]; snprintf(to, sizeof to, "%s/session.log", j->dir);
		FILE *in = fopen("session.log", "rb"), *out = in ? fopen(to, "wb") : 0;
		if (in && out) { char b[65536]; size_t n; while ((n = fread(b, 1, sizeof b, in)) > 0) fwrite(b, 1, n, out); }
		if (out) fclose(out);
		if (in) fclose(in);
	}
	free(j->px); free(j);
	return 0;
}
static void hist_save(int mark) {
	const uint32_t len = hist_len(); if (!len || !hist_head) return;
	const uint32_t n = hist_head < len ? hist_head : len, first = hist_head - n;
	extern uint64_t display_frames(void);
	HistWrite *j = calloc(1, sizeof *j); if (!j) return;
	snprintf(j->dir, sizeof j->dir, "captures/f5_%llu", (unsigned long long)display_frames());
	mkdir("captures", 0755); mkdir(j->dir, 0755);
	fprintf(stderr, "frame history at F5 mark %d: the last %u presents (pictures and this log in %s/):\n", mark, n, j->dir);
	for (uint32_t k = first; k < hist_head; k++) {
		const HistRec *r = &hist[k % len];
		char sc[256]; int sl = 0; sc[0] = 0;
		for (int q = 0; q < r->nsc && sl < (int)sizeof sc - 40; q++) sl += snprintf(sc + sl, sizeof sc - (size_t)sl, "%s%#x %u by %s", q ? ", " : "; scenes since the last present: ", r->sc[q].base, r->sc[q].draws, r->sc[q].th);
		fprintf(stderr, "  frame %llu: buffer %#x, %u draws into it (%u HUD, %u skipped while building, %u on the software path), shown from %s%s%s\n", (unsigned long long)r->frame, r->base,
		        r->n[DISP_DRAWS], r->n[DISP_HUD], r->n[DISP_SKIPPED], r->n[DISP_SOFT], r->from_gpu ? "the GPU" : "guest memory", r->img ? "" : ", no picture", sc);
	}
	for (uint32_t k = first; k < hist_head; k++) if (hist[k % len].img && hist_tex[k % len]) j->n++;
	const size_t one = 4u * hist_w * hist_h;
	SDL_GPUTransferBuffer *xb = 0;
	if (j->n) { SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = (Uint32)(one * j->n) }; xb = SDL_CreateGPUTransferBuffer(gpu(), &xci); }
	SDL_GPUCommandBuffer *cmd = xb ? SDL_AcquireGPUCommandBuffer(gpu()) : 0;
	if (!cmd) { if (xb) SDL_ReleaseGPUTransferBuffer(gpu(), xb); free(j); return; }
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd); uint32_t i = 0;
	for (uint32_t k = first; k < hist_head; k++) {
		const HistRec *r = &hist[k % len]; if (!r->img || !hist_tex[k % len]) continue;
		SDL_GPUTextureRegion src = { .texture = hist_tex[k % len], .w = hist_w, .h = hist_h, .d = 1 };
		SDL_GPUTextureTransferInfo dst = { .transfer_buffer = xb, .offset = (Uint32)(one * i), .pixels_per_row = hist_w, .rows_per_layer = hist_h };
		SDL_DownloadFromGPUTexture(cp, &src, &dst); j->frame[i++] = r->frame;
	}
	SDL_EndGPUCopyPass(cp);
	SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
	if (f) { SDL_WaitForGPUFences(gpu(), true, &f, 1); SDL_ReleaseGPUFence(gpu(), f); }
	const uint8_t *px = SDL_MapGPUTransferBuffer(gpu(), xb, false);
	j->w = hist_w; j->h = hist_h; j->px = px ? malloc(one * j->n) : 0;
	if (j->px) memcpy(j->px, px, one * j->n);
	if (px) SDL_UnmapGPUTransferBuffer(gpu(), xb);
	SDL_ReleaseGPUTransferBuffer(gpu(), xb);
	pthread_t t;
	if (!j->px || pthread_create(&t, 0, hist_write, j)) { free(j->px); free(j); return; }
	pthread_detach(t);
}
/* Senran v75 (RAM plateau): idle GPU surfaces released, identity kept.
 * v74: views stepped 1.0 -> 100.6 MB (5 views, +31.8 MB a step at 2x) with no
 * eviction, and every target kept its fetch_copy/snap/lo/mv auxiliaries
 * forever (each up to a full scaled target). All of them are recreatable on
 * a null pointer -- fetch_copy (draw path), snap (target_snapshot), lo
 * (target_lo), mv (mv_target), a view's tex (view_entry/mip_view, taught the
 * null case above) -- so past RECOMP_TARGET_AUX_IDLE_FRAMES (default 600 =
 * 20 s at 30 fps, 0 = off) without being drawn/sampled they are released at
 * present (batch already flushed; batch_retire covers any pending use).
 * Colour/own_depth go at 4x that idle: gpu_dirty pixels are downloaded to
 * guest memory first, get_target recreates colour on next use and cpu_dirty
 * re-uploads -- every other reader already guards !color and falls back to
 * guest memory (target_view, present search, guest writing/reading), which
 * holds the downloaded bytes. Never the display base, never scene_entry,
 * never with a pending readback. DESTROY_RENDER_TARGET's double-destroy
 * warning is unrelated: that is gpu.c's guest handle tombstone table, no
 * TargetEntry is touched by it. Checked every present (64 entries, no
 * allocation); aux_freed accumulates the estimate for the mem line. */
static uint64_t aux_freed_bytes;
static int target_aux_idle_frames(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_TARGET_AUX_IDLE_FRAMES"); v = e && *e ? atoi(e) : 600; if (v < 0) v = 0; } return v; }
static void target_aux_sweep(uint32_t base) {
	const int idle = target_aux_idle_frames();
	if (!idle || !gpu() || scene_open) return;
	const uint64_t now = gpu_frame_no + 1;   /* drawn_frame/view_frame are stamped gpu_frame_no+1 */
	for (int i = 0; i < ntargets; i++) {
		TargetEntry *e = &targets[i];
		if (!e->addr || e == scene_entry || e->addr == base || !e->drawn_frame) continue;
		const uint64_t age = now > e->drawn_frame ? now - e->drawn_frame : 0;
		if (age <= (uint64_t)idle) continue;
		const uint64_t px = (uint64_t)e->width * e->height * e->sx * e->sy / 16;
		SDL_GPUTexture **aux[4] = { &e->fetch_copy, &e->snap, &e->lo, &e->mv };
		const uint64_t aux_b[4] = { px * kind_bytes(e->kind), px * kind_bytes(e->kind),
			(uint64_t)e->width * e->height * kind_bytes(e->kind), px * 4 };   /* mv is R16G16 */
		for (int k = 0; k < 4; k++) if (*aux[k]) {
			batch_retire(*aux[k], "idle target aux released");
			SDL_ReleaseGPUTexture(gpu(), *aux[k]); *aux[k] = 0;
			aux_freed_bytes += aux_b[k];
		}
		e->snap_gen = 0;   /* no snapshot: a view of it must rebuild (snap2 requires best->snap too) */
		if (age <= (uint64_t)idle * 4 || !e->color) continue;
		int pending_rb = 0;
		for (int r = 0; r < nreadbacks; r++) if (readbacks[r].e == e) pending_rb = 1;
		if (pending_rb) continue;   /* lands within a frame or two; retry next present */
		if (e->gpu_dirty) { sync_why = "(idle target release)"; target_download_to_guest(e); }
		if (e->gpu_dirty) continue;   /* download failed (OOM): keep the only copy of the pixels */
		batch_retire(e->color, "idle target released");
		SDL_ReleaseGPUTexture(gpu(), e->color); e->color = 0;
		aux_freed_bytes += px * kind_bytes(e->kind);
		if (e->own_depth) {
			batch_retire(e->own_depth, "idle target depth released");
			SDL_ReleaseGPUTexture(gpu(), e->own_depth);
			if (e->depth == e->own_depth) e->depth = 0;
			e->own_depth = 0; aux_freed_bytes += px * 4;
		}
		e->cpu_dirty = 1; e->gpu_dirty = 0; e->arm_clock = 0;
	}
	for (int i = 0; i < MAXDEPTHG; i++) {   /* v76: depth preload scratch was never swept (pre_z R32F + pre_s R8, recreatable key-on-null, released as a pair) */
		DepthEntry *d = &depthsg[i];
		if (!d->pre_z || !d->used_frame) continue;
		const uint64_t age = now > d->used_frame ? now - d->used_frame : 0;
		if (age <= (uint64_t)idle) continue;
		const uint64_t px = (uint64_t)d->w * d->h * d->sx * d->sy / 16;
		batch_retire(d->pre_z, "idle depth preload released");
		SDL_ReleaseGPUTexture(gpu(), d->pre_z); d->pre_z = 0; aux_freed_bytes += px * 4;
		if (d->pre_s) { batch_retire(d->pre_s, "idle depth preload released"); SDL_ReleaseGPUTexture(gpu(), d->pre_s); d->pre_s = 0; aux_freed_bytes += px; }
	}
	for (int i = 0; i < nviews; i++) {
		TexEntry *v = &views[i];
		if (!v->tex || !v->view_frame) continue;
		const uint64_t age = now > v->view_frame ? now - v->view_frame : 0;
		if (age <= (uint64_t)idle) continue;
		batch_retire(v->tex, "idle view released");
		SDL_ReleaseGPUTexture(gpu(), v->tex); v->tex = 0;
		aux_freed_bytes += v->bytes; v->bytes = 0;
		v->view_src = 0; v->view_gen = 0;   /* samplers kept (small, reused on recreation) */
	}
}
void gfx_gpu_present(uint32_t base, uint32_t width, uint32_t height, uint32_t pitch, uint32_t format) {
	if (serial_gap_on()) {   /* frame boundary + the 5 s proof line (serial_gap.h) */
		sg_present(&serial_gap, plat_now_us());
		static uint64_t sg_last; const uint64_t sg_now = SDL_GetTicksNS();
		if (!sg_last) sg_last = sg_now;
		else if (sg_now - sg_last >= 5000000000ull) { char line[256];
			if (sg_format(&serial_gap, line, sizeof line))
				fprintf(stderr, "    gpu %s | state-memo saved %llu vp/sc sets (RECOMP_ISSUE_STATE_MEMO=%s)\n",
				        line, (unsigned long long)n_state_memo_saved, issue_state_memo_on() ? "on" : "0");
			sg_last = sg_now; }
	}
	fsr_update();   /* (FSR's setting, once a frame) */
	static int stats = -1; if (stats < 0) stats = getenv("RECOMP_GPU_STATS") != 0;
	render_scale_init();
	hud_note_present(base); hud_movie_update(); /* v78 */
	/* Completion adds the display thread's pre-wait to the total and clears it. */
	const uint64_t readback_prewait_us = prewait_us;
	if (gpu()) { batch_flush("present"); readbacks_complete_at_present(); vis_complete(0); target_aux_sweep(base); }   /* normally empty: the scene's end flushed; the CPU reads its readbacks from the next frame on. v75: idle aux/view/target release at this quiescent point */
	if (gpu() && fence_stats_on()) fence_stats_present();
	{	/* Kedip diagnostic (2026-12-23): one aggregate line per 60
		 * presents (the half-census cadence) putting every Full-mode
		 * flicker suspect in the SAME window, so a skill/
		 * transformation burst can be read against them at once:
		 * present supersede/bunching (window dropped/repeat/fast +
		 * post presents vs 60 guest presents), Shadow Half
		 * alternate-frame skip (skip/run frames), post FXAA/CAS/
		 * framegen-blend passes, fb-blend accepted/rejected and its
		 * alpha-squared subset, and the fx routing (half-layer /
		 * blocked-untagged / whole-fallback by reason / thinned,
		 * which must stay 0). ui-always-* are the depth-ALWAYS
		 * blended presented draws (UI/cutin/lettering candidates)
		 * by blend bucket. Counters only; no behaviour change, no
		 * present/mailbox/grid/margin touched. */
		static unsigned kedip_presents;
		static struct { uint64_t fx_draws, fx_thinned, fx_skipped, shadow_skip_draws;
			uint64_t half_draws, blocked, whole, whole_reason[HALF_R_N];
			uint64_t ui[KEDIP_UI_N], fb_asq, fb_acc, fb_rej;
			uint64_t shadow_skip_fr, shadow_run_fr;
			unsigned long long post[9], dropped, repeat, fast; } kp;
		if (++kedip_presents >= 60) {
			extern void post_window_stats(unsigned long long out[9]);
			extern void window_pacing_info(unsigned long long *, unsigned long long *,
			                               unsigned long long *, float *, float *)
				__attribute__((weak));
			unsigned long long pw[9] = {0}, dropped = 0, repeat = 0, fast = 0;
			post_window_stats(pw);
			if (window_pacing_info) window_pacing_info(&dropped, &repeat, &fast, 0, 0);
			const uint64_t fb_acc = v88c[V88_FB_ACC];
			const uint64_t fb_rej = v88c[V88_FB_REJ_UNCLASS] + v88c[V88_FB_REJ_OWNBLEND]
				+ v88c[V88_FB_REJ_KIND] + v88c[V88_FB_REJ_KEEPF16]
				+ v88c[V88_FB_REJ_STENCIL] + v88c[V88_FB_REJ_OFF] + v88c[V88_FB_REJ_MODE];
			const double f = 60.0;
			fprintf(stderr, "    gpu kedip-diag: win60 fx-mode %d shadow-mode %d fx-draws %.1f/fr skipped %.1f thinned %.1f fx-half %.1f blocked-untagged %.1f whole-fallback %.1f (light %.1f block %.1f dir %.1f cap %.1f scene %.1f off %.1f) ui-always-blend %.1f/fr (add %.1f alpha-over %.1f frag %.1f other %.1f) fb-acc %.1f/fr fb-asq %.1f fb-rej %.1f shadow-skip %.1f draws/fr skip-frames %llu/60 run-frames %llu/60 present dropped+%llu repeat+%llu fast+%llu post presents+%llu fxaa+%llu cas+%llu blend+%llu\n",
			        effects_mode(), shadow_mode(),
			        (fx_stats.fx_effect_draws - kp.fx_draws) / f,
			        (fx_stats.fx_skipped - kp.fx_skipped) / f,
			        (fx_stats.fx_thinned - kp.fx_thinned) / f,
			        (half_stats.fx_draws - kp.half_draws) / f,
			        (half_stats.fx_blocked_untagged - kp.blocked) / f,
			        (half_stats.fx_whole_fallback - kp.whole) / f,
			        (half_stats.fx_whole_by_reason[HALF_R_LIGHT] - kp.whole_reason[HALF_R_LIGHT]) / f,
			        (half_stats.fx_whole_by_reason[HALF_R_BLOCK] - kp.whole_reason[HALF_R_BLOCK]) / f,
			        (half_stats.fx_whole_by_reason[HALF_R_DIR] - kp.whole_reason[HALF_R_DIR]) / f,
			        (half_stats.fx_whole_by_reason[HALF_R_CAP] - kp.whole_reason[HALF_R_CAP]) / f,
			        (half_stats.fx_whole_by_reason[HALF_R_SCENE] - kp.whole_reason[HALF_R_SCENE]) / f,
			        (half_stats.fx_whole_by_reason[HALF_R_OFF] - kp.whole_reason[HALF_R_OFF]) / f,
			        (kedip_stats.ui_always[KEDIP_UI_ADD] + kedip_stats.ui_always[KEDIP_UI_ALPHA_OVER]
			         + kedip_stats.ui_always[KEDIP_UI_FRAG] + kedip_stats.ui_always[KEDIP_UI_OTHER]
			         - kp.ui[KEDIP_UI_ADD] - kp.ui[KEDIP_UI_ALPHA_OVER]
			         - kp.ui[KEDIP_UI_FRAG] - kp.ui[KEDIP_UI_OTHER]) / f,
			        (kedip_stats.ui_always[KEDIP_UI_ADD] - kp.ui[KEDIP_UI_ADD]) / f,
			        (kedip_stats.ui_always[KEDIP_UI_ALPHA_OVER] - kp.ui[KEDIP_UI_ALPHA_OVER]) / f,
			        (kedip_stats.ui_always[KEDIP_UI_FRAG] - kp.ui[KEDIP_UI_FRAG]) / f,
			        (kedip_stats.ui_always[KEDIP_UI_OTHER] - kp.ui[KEDIP_UI_OTHER]) / f,
			        (fb_acc - kp.fb_acc) / f,
			        (kedip_stats.fb_asq - kp.fb_asq) / f,
			        (fb_rej - kp.fb_rej) / f,
			        (fx_stats.shadow_pass_skipped_draws - kp.shadow_skip_draws) / f,
			        (unsigned long long)(kedip_stats.shadow_skip_frames - kp.shadow_skip_fr),
			        (unsigned long long)(kedip_stats.shadow_run_frames - kp.shadow_run_fr),
			        dropped - kp.dropped, repeat - kp.repeat, fast - kp.fast,
			        pw[0] - kp.post[0], pw[1] - kp.post[1], pw[4] - kp.post[4], pw[8] - kp.post[8]);
			kp.fx_draws = fx_stats.fx_effect_draws; kp.fx_thinned = fx_stats.fx_thinned;
			kp.fx_skipped = fx_stats.fx_skipped;
			kp.shadow_skip_draws = fx_stats.shadow_pass_skipped_draws;
			kp.half_draws = half_stats.fx_draws; kp.blocked = half_stats.fx_blocked_untagged;
			kp.whole = half_stats.fx_whole_fallback;
			memcpy(kp.whole_reason, half_stats.fx_whole_by_reason, sizeof kp.whole_reason);
			memcpy(kp.ui, kedip_stats.ui_always, sizeof kp.ui);
			kp.fb_asq = kedip_stats.fb_asq; kp.fb_acc = fb_acc; kp.fb_rej = fb_rej;
			kp.shadow_skip_fr = kedip_stats.shadow_skip_frames;
			kp.shadow_run_fr = kedip_stats.shadow_run_frames;
			memcpy(kp.post, pw, sizeof kp.post);
			kp.dropped = dropped; kp.repeat = repeat; kp.fast = fast;
			kedip_presents = 0;
		}
	}
	if (pass_count_on()) { char line[1024]; if (pc_frame(&pass_count, 60, line, sizeof line)) {
		fprintf(stderr, "    %s\n", line);
		fprintf(stderr, "    pipe-switch: %.1f switches/frame of %.1f draws/frame (%.0f%% switch) over 60 presents\n",
		        n_pipe_switch / 60.0, n_pipe_draws / 60.0, n_pipe_draws ? 100.0 * (double)n_pipe_switch / (double)n_pipe_draws : 0.0);
		fprintf(stderr, "    depthless-seg: %.2f segments/frame, %.1f draws/frame over 60 presents\n", n_depthless_seg / 60.0, n_depthless_draws / 60.0);
		n_pipe_switch = n_pipe_draws = 0; n_depthless_seg = n_depthless_draws = 0;
	} }

	if (rame_census_on()) {   /* census rame: satu baris per 60 present, jendela sama kedip/pass-count */
		static unsigned rame_presents;
		static uint64_t rp_v88[V88_N];
		static uint64_t rp_mob_g, rp_mob_d, rp_fx_g, rp_fx_d, rp_whole, rp_untag;
		if (++rame_presents >= 60) {
			const double f = 60.0;
			const RameCensus *c = &rame_acc;
			fprintf(stderr, "    gpu rame-census: win60 seg %.2f/fr seg-draws %.1f/fr presented-seg %.2f presented-draws %.1f max-seg-draws %u indices %.0f/fr | colorless seg %.2f/fr draws %.1f/fr attach %.3f Mpx/fr (presented %.2f seg %.3f Mpx, offscreen %.2f seg %.3f Mpx) mixed-seg %.2f/fr long-run>=8 %.2f/fr draws %.1f/fr split-attach %.3f Mpx/fr | blended %.1f/fr scissor<=%.2f screens/fr kill %.1f/fr kill-blended %.1f/fr kill-smp %.1f/fr kill-scissor<=%.2f fetch %.1f/fr fp-disabled %.1f/fr mask0 %.1f/fr depth-write %.1f/fr depth-always %.1f/fr hud %.1f/fr mob-tag %.1f/fr fx-tag %.1f/fr | fetch-copy %.3f Mpx/fr req %.1f/fr coal %.1f/fr view %.2f MB/fr shadow %.2f MB/fr shadow-reuse %.1f/fr %.2f MB/fr fb-acc %.1f/fr | half mob groups %.2f/fr draws %.1f/fr fx groups %.2f/fr draws %.1f/fr fx-whole-fallback %.1f/fr fx-blocked-untagged %.1f/fr\n",
			        c->segments / f, c->draws / f, c->presented_segments / f, c->presented_draws / f,
			        c->max_segment_draws, c->indices / f,
			        c->colorless_segments / f, c->colorless_draws / f, c->colorless_mpx / f,
			        c->colorless_presented_segments / f, c->colorless_presented_mpx / f,
			        c->colorless_offscreen_segments / f, c->colorless_offscreen_mpx / f,
			        c->mixed_segments / f, c->mixed_long_runs / f, c->mixed_long_run_draws / f,
			        c->mixed_long_run_mpx / f,
			        c->blended_draws / f, c->blended_scissor_screens / f,
			        c->kill_draws / f, c->kill_blended_draws / f, c->kill_smp / f,
			        c->kill_scissor_screens / f, c->fetch_draws / f, c->fp_disabled_draws / f,
			        c->mask0_draws / f, c->depth_write_draws / f, c->depth_always_draws / f,
			        c->hud_draws / f, c->mob_tag_draws / f, c->fx_tag_draws / f,
			        (v88c[V88_FETCH_PX] - rp_v88[V88_FETCH_PX]) / 1000000.0 / f,
			        (v88c[V88_FETCH_REQ] - rp_v88[V88_FETCH_REQ]) / f,
			        (v88c[V88_FETCH_COAL] - rp_v88[V88_FETCH_COAL]) / f,
			        (v88c[V88_VIEW_BYTES] - rp_v88[V88_VIEW_BYTES]) / 1048576.0 / f,
			        (v88c[V88_SHADOW_BYTES] - rp_v88[V88_SHADOW_BYTES]) / 1048576.0 / f,
			        (v88c[V88_SHADOW_REUSE] - rp_v88[V88_SHADOW_REUSE]) / f,
			        (v88c[V88_SHADOW_REUSE_BYTES] - rp_v88[V88_SHADOW_REUSE_BYTES]) / 1048576.0 / f,
			        (v88c[V88_FB_ACC] - rp_v88[V88_FB_ACC]) / f,
			        (half_stats.mob_groups - rp_mob_g) / f, (half_stats.mob_draws - rp_mob_d) / f,
			        (half_stats.fx_groups - rp_fx_g) / f, (half_stats.fx_draws - rp_fx_d) / f,
			        (half_stats.fx_whole_fallback - rp_whole) / f,
			        (half_stats.fx_blocked_untagged - rp_untag) / f);
			memcpy(rp_v88, v88c, sizeof rp_v88);
			rp_mob_g = half_stats.mob_groups; rp_mob_d = half_stats.mob_draws;
			rp_fx_g = half_stats.fx_groups; rp_fx_d = half_stats.fx_draws;
			rp_whole = half_stats.fx_whole_fallback; rp_untag = half_stats.fx_blocked_untagged;
			memset(&rame_acc, 0, sizeof rame_acc);
			rame_presents = 0;
		}
	}
	{	/* Senran v99 mapped counters in session log, one line/5 s (perf CSV has per-second deltas) */
		static uint64_t mapped_last; static MappedBufferStats mapped_prev; static uint32_t mapped_frames;
		mapped_frames++;
		const uint64_t now = SDL_GetTicksNS();
		if (!mapped_last) mapped_last = now;
		else if (now - mapped_last >= 5000000000ull) {
			MappedBufferStats cur; gfx_gpu_mapped_stats(&cur);
			const double f = mapped_frames ? mapped_frames : 1;
			fprintf(stderr, "    gpu mapped v106: cache %s entries %u %u/%u KiB hit %.1f miss %.1f evict %.1f fallback %.1f/frame | memcpy KB/frame v %.1f i %.1f ldst %.1f uni %.1f | upload KB/frame v %.1f i %.1f ldst %.1f uni %.1f | clean %.1f (%.1f KB) dirty %.1f (%.1f KB) small %.1f large %.1f push-uni %.1f (%.1f KB) hash %.3f ms cache-upload %.3f ms/frame | dedup hit %.1f (%.1f KB) cmp %.1f %.3f ms/frame | gen hit %.1f dirty %.1f hash-avoided %.1f KB/frame | uni-bda hit %.1f fallback %.1f avoided %.1f KB rec %.3f ms/frame | protect %.1f calls %.1f pages false-dirty %.1f/frame | ram-attr cache-idx %u KiB vtx %u KiB tex %llu KiB\n",
				cur.cache_on ? "ON" : "off", cur.cache_entries, cur.cache_kb, cur.cache_budget_kb,
				(cur.cache_hit - mapped_prev.cache_hit) / f, (cur.cache_miss - mapped_prev.cache_miss) / f,
				(cur.cache_evict - mapped_prev.cache_evict) / f, (cur.cache_fallback - mapped_prev.cache_fallback) / f,
				(cur.memcpy_vertex - mapped_prev.memcpy_vertex) / 1024.0 / f, (cur.memcpy_index - mapped_prev.memcpy_index) / 1024.0 / f,
				(cur.memcpy_ldst - mapped_prev.memcpy_ldst) / 1024.0 / f, (cur.memcpy_uniform - mapped_prev.memcpy_uniform) / 1024.0 / f,
				(cur.upload_vertex - mapped_prev.upload_vertex) / 1024.0 / f, (cur.upload_index - mapped_prev.upload_index) / 1024.0 / f,
				(cur.upload_ldst - mapped_prev.upload_ldst) / 1024.0 / f, (cur.upload_uniform - mapped_prev.upload_uniform) / 1024.0 / f,
				(cur.clean_reuse - mapped_prev.clean_reuse) / f, (cur.clean_bytes - mapped_prev.clean_bytes) / 1024.0 / f,
				(cur.dirty - mapped_prev.dirty) / f, (cur.dirty_bytes - mapped_prev.dirty_bytes) / 1024.0 / f,
				(cur.small_count - mapped_prev.small_count) / f, (cur.large_count - mapped_prev.large_count) / f,
				(cur.push_uniform_count - mapped_prev.push_uniform_count) / f, (cur.push_uniform_bytes - mapped_prev.push_uniform_bytes) / 1024.0 / f,
				(cur.hash_us - mapped_prev.hash_us) / 1000.0 / f, (cur.cache_upload_us - mapped_prev.cache_upload_us) / 1000.0 / f,
				(cur.dedup_hit - mapped_prev.dedup_hit) / f, (cur.dedup_bytes - mapped_prev.dedup_bytes) / 1024.0 / f,
				(cur.dedup_cmp - mapped_prev.dedup_cmp) / f, (cur.dedup_cmp_us - mapped_prev.dedup_cmp_us) / 1000.0 / f,
				(cur.gen_hit - mapped_prev.gen_hit) / f, (cur.gen_dirty - mapped_prev.gen_dirty) / f,
				(cur.gen_hash_avoided_bytes - mapped_prev.gen_hash_avoided_bytes) / 1024.0 / f,
				(cur.uniform_bda_hit - mapped_prev.uniform_bda_hit) / f, (cur.uniform_bda_fallback - mapped_prev.uniform_bda_fallback) / f,
				(cur.uniform_bda_bytes_avoided - mapped_prev.uniform_bda_bytes_avoided) / 1024.0 / f,
				(cur.uniform_recording_us - mapped_prev.uniform_recording_us) / 1000.0 / f,
				(cur.protect_calls - mapped_prev.protect_calls) / f, (cur.protect_pages - mapped_prev.protect_pages) / f,
				(cur.false_dirty - mapped_prev.false_dirty) / f,
				cur.cache_kb, cur.vtx_kb, (unsigned long long)(tex_bytes >> 10));
			mapped_prev = cur; mapped_last = now; mapped_frames = 0;
		}
	}
	if (record_stats_on()) {   /* Senran v68: recording split, one line/sec */
		static uint64_t rs_last; static uint32_t rs_frames;
		rs_frames++;
		const uint64_t rs_now = SDL_GetTicksNS();
		if (!rs_last) rs_last = rs_now;
		else if (rs_now - rs_last >= 1000000000ull) {
			const double f = rs_frames ? rs_frames : 1;
			fprintf(stderr, "    gpu record: %.1f draws/frame record %.2f ms (hud %.2f bounds %.2f uniform %.2f) issue %.2f ms | issued %.1f pipe %.1f vp %.1f sc %.1f stencil %.1f storage %.1f vu push %.1f same %.1f fu push %.1f same %.1f fsamp bind %.1f same %.1f vsamp bind %.1f same %.1f index %.1f draw %.1f (per frame)\n",
				rec_stats.draws / f, rec_stats.t_record / 1e3 / f, rec_stats.t_hud / 1e3 / f, rec_stats.t_bounds / 1e3 / f, rec_stats.t_uniform / 1e3 / f, rec_stats.t_issue / 1e3 / f,
				rec_stats.issued / f, rec_stats.pipe_bind / f, rec_stats.vp_set / f, rec_stats.sc_set / f, rec_stats.stencil_set / f, rec_stats.storage_bind / f,
				rec_stats.vu_push / f, rec_stats.vu_same / f, rec_stats.fu_push / f, rec_stats.fu_same / f,
				rec_stats.fsamp_bind / f, rec_stats.fsamp_same / f, rec_stats.vsamp_bind / f, rec_stats.vsamp_same / f,
				rec_stats.index_bind / f, rec_stats.draw_calls / f);
			{ DescCensusSnap dc; desc_census_snapshot(&desc_census, &dc);
			  static UssePerfStats memo_prev; UssePerfStats up; usse_perf_stats(&up);
			  fprintf(stderr, "    gpu desc-census: %.1f draws/frame distinct %d layout-switch %.1f/frame same-layout %.1f%% top1 %.1f%% top3 %.1f%% overflow %llu | usse-memo hit %.1f/frame dirty %.2f false-dirty %.2f protect %.2f disarm %llu hash-avoided %.0f KiB/frame verify-fail %llu\n",
			    dc.draws / f, dc.distinct, dc.switches / f,
			    dc.draws ? 100.0 * (double)dc.same_prev / (double)dc.draws : 0,
			    dc.draws ? 100.0 * (double)dc.top_count[0] / (double)dc.draws : 0,
			    dc.draws ? 100.0 * (double)(dc.top_count[0] + dc.top_count[1] + dc.top_count[2]) / (double)dc.draws : 0,
			    (unsigned long long)dc.overflow,
			    (up.memo_hit - memo_prev.memo_hit) / f, (up.memo_dirty - memo_prev.memo_dirty) / f,
			    (up.memo_false_dirty - memo_prev.memo_false_dirty) / f, (up.memo_protect - memo_prev.memo_protect) / f,
			    (unsigned long long)(up.memo_disarm - memo_prev.memo_disarm),
			    (up.memo_avoided_bytes - memo_prev.memo_avoided_bytes) / 1024.0 / f,
			    (unsigned long long)up.memo_verify_fail);
			  memo_prev = up; desc_census_reset(&desc_census); }
			{ /* vc215 perf activation: hud bounds cache + tex hint index +
			     texture re-checks (texhash_ms attribution), per frame */
			  static uint64_t bh, bm, be, bf, th, ts, tse, tp;
			  static uint32_t tb, tc;   /* reset by the gpu-stats block: delta in u32 */
			  uint64_t h, m, e2, fe; gfx_bounds_stats(&h, &m, &e2, &fe);
			  fprintf(stderr, "    gpu hudcache: hit %.1f miss %.1f early %.1f fetch %.1f/frame | texidx hit %.1f scan %.1f scan-entries %.1f/frame | tex binds %.1f recheck %.1f pages-hashed %.1f/frame\n",
			    (h - bh) / f, (m - bm) / f, (e2 - be) / f, (fe - bf) / f,
			    (n_texidx_hit - th) / f, (n_texidx_scan - ts) / f, (n_texidx_scan_entries - tse) / f,
			    (uint32_t)(n_tex_binds - tb) / f, (uint32_t)(n_tex_checked - tc) / f, (n_pages_hashed - tp) / f);
			  bh = h; bm = m; be = e2; bf = fe; th = n_texidx_hit; ts = n_texidx_scan; tse = n_texidx_scan_entries;
			  tb = n_tex_binds; tc = n_tex_checked; tp = n_pages_hashed; }
			memset(&rec_stats, 0, sizeof rec_stats); rs_last = rs_now; rs_frames = 0;
		}
	}
	{	/* Senran v13: the mixed-layer/overdraw/YUV counters, once a second (with the fence/pass stats
		 * when those are on, on their own when RECOMP_OVERDRAW_LOG or the mixed layer is). Areas are
		 * fullscreen-equivalents a frame: candidate area is what the 1x layer takes off the scaled
		 * scene, composite area what the delta pass puts back. */
		static uint64_t last_log; static uint32_t frames;
		frames++;
		const uint64_t now = SDL_GetTicksNS();
		if ((effect_layer_on() || overdraw_on() || od_stats.yuv_uploads || effects_mode() || shadow_mode() || sub3d_mode()) && now - last_log >= 1000000000ull) {
			const double f = frames ? frames : 1;
			fprintf(stderr, "    gpu overdraw: effect cfg %.2fx layer-created %ux%u%s, blended-2d %.2f draws %.2f screen/frame, candidate-2d %.2f draws %.2f screen/frame (hud %.2f), moved groups %.2f composites %.2f moved-draws %.2f/frame (%.2f screen/frame), max sum/box %.2f (1x+0.5x needs >=4), bounds-skipped-1x %.2f/frame, yuv gpu uploads %.2f/frame (v156 Pintar engages render>1x; 1x battle effects via Reduced half/whole-fallback/sub3d)\n",
			        effect_scale(), last_mix_w, last_mix_h, last_mix_w ? "" : " (never)",
			        od_stats.blended_draws / f, od_stats.blended_area / f, od_stats.cand_draws / f, od_stats.cand_area / f, od_stats.cand_hud / f,
			        od_stats.groups / f, od_stats.composites / f, od_stats.moved_draws / f, od_stats.composite_area / f, od_stats.max_sum_box, od_stats.bounds_skipped_1x / f, od_stats.yuv_uploads / f);
			if (od_stats.rej_depth || od_stats.rej_area || od_stats.rej_blend || od_stats.rej_fetch || od_stats.rej_w || od_stats.rej_other || od_stats.rej_group)
				fprintf(stderr, "    gpu mix-reject/frame: depth %.2f area %.2f blend %.2f (func %.2f src %.2f dst %.2f) fetch %.2f w %.2f other %.2f group-unprofitable %.2f\n",
				        od_stats.rej_depth / f, od_stats.rej_area / f, od_stats.rej_blend / f, od_stats.rej_blend_func / f, od_stats.rej_blend_src / f, od_stats.rej_blend_dst / f, od_stats.rej_fetch / f,
				        od_stats.rej_w / f, od_stats.rej_other / f, od_stats.rej_group / f);
			{ static FxShadowStats fx_prev;
			  static uint64_t fx_rej_prev[FX_REJ_N];
			  fprintf(stderr, "    gpu effects/shadow: effects_mode %d shadow_mode %d effect draws %.1f/frame skipped %.1f thinned %.1f shadow-pass-skipped %.1f white-binds %.1f (per frame) rej offscreen %.1f opaque %.1f depth-write %.1f depth-always(UI) %.1f stencil/vis/fp %.1f\n",
			          effects_mode(), shadow_mode(),
			          (fx_stats.fx_effect_draws - fx_prev.fx_effect_draws) / f,
			          (fx_stats.fx_skipped - fx_prev.fx_skipped) / f,
			          (fx_stats.fx_thinned - fx_prev.fx_thinned) / f,
			          (fx_stats.shadow_pass_skipped_draws - fx_prev.shadow_pass_skipped_draws) / f,
			          (fx_stats.shadow_white_binds - fx_prev.shadow_white_binds) / f,
			          (fx_rej[FX_REJ_OFFSCREEN] - fx_rej_prev[FX_REJ_OFFSCREEN]) / f,
			          (fx_rej[FX_REJ_OPAQUE] - fx_rej_prev[FX_REJ_OPAQUE]) / f,
			          (fx_rej[FX_REJ_DEPTH_WRITE] - fx_rej_prev[FX_REJ_DEPTH_WRITE]) / f,
			          (fx_rej[FX_REJ_DEPTH_ALWAYS] - fx_rej_prev[FX_REJ_DEPTH_ALWAYS]) / f,
			          (fx_rej[FX_REJ_STENCIL_VIS_FP] - fx_rej_prev[FX_REJ_STENCIL_VIS_FP]) / f);
			  fx_prev = fx_stats; memcpy(fx_rej_prev, fx_rej, sizeof fx_rej); }
			if (sub3d_mode()) {
				static struct { uint64_t groups, draws, ui, fb[SUB3D_R_N], seen, ok, cand, blk[SUB3D_B_N]; } sp;
				fprintf(stderr, "    gpu sub3d: mode %d (3D %.2fx %ux%u, UI scene-scale) groups %.2f/frame 3d-draws %.1f/frame ui-draws %.1f/frame seen %.2f ok %.2f cand3d %.1f fallback/frame scene %.2f movie %.2f scale %.2f depth %.2f split %.2f light %.2f runs %.2f block %.2f widen %.2f blk/frame vis %.1f stUI %.1f hud %.1f stW %.1f pts %.1f vp %.1f fetch %.1f binds %.1f blend %.1f q %.1f view %.1f last vis %ux%u stride %ux%u gs %d/%d draws %d 3d %d runs %d blk %d why %s movie %d\n",
				        sub3d_mode(), (double)sub3d_factor(sub3d_mode()), sub_w, sub_h,
				        (sub3d_stats.groups - sp.groups) / f, (sub3d_stats.draws - sp.draws) / f,
				        (sub3d_stats.ui_draws - sp.ui) / f,
				        (sub3d_stats.seen - sp.seen) / f, (sub3d_stats.ok - sp.ok) / f,
				        (sub3d_stats.cand3d - sp.cand) / f,
				        (sub3d_stats.fallback[SUB3D_R_SCENE] - sp.fb[SUB3D_R_SCENE]) / f,
				        (sub3d_stats.fallback[SUB3D_R_MOVIE] - sp.fb[SUB3D_R_MOVIE]) / f,
				        (sub3d_stats.fallback[SUB3D_R_SCALE] - sp.fb[SUB3D_R_SCALE]) / f,
				        (sub3d_stats.fallback[SUB3D_R_DEPTH] - sp.fb[SUB3D_R_DEPTH]) / f,
				        (sub3d_stats.fallback[SUB3D_R_SPLIT] - sp.fb[SUB3D_R_SPLIT]) / f,
				        (sub3d_stats.fallback[SUB3D_R_LIGHT] - sp.fb[SUB3D_R_LIGHT]) / f,
				        (sub3d_stats.fallback[SUB3D_R_RUNS] - sp.fb[SUB3D_R_RUNS]) / f,
				        (sub3d_stats.fallback[SUB3D_R_BLOCK] - sp.fb[SUB3D_R_BLOCK]) / f,
				        (sub3d_stats.fallback[SUB3D_R_WIDEN] - sp.fb[SUB3D_R_WIDEN]) / f,
				        (sub3d_stats.blk[SUB3D_B_VIS] - sp.blk[SUB3D_B_VIS]) / f,
				        (sub3d_stats.blk[SUB3D_B_STENCIL_UI] - sp.blk[SUB3D_B_STENCIL_UI]) / f,
				        (sub3d_stats.blk[SUB3D_B_HUD] - sp.blk[SUB3D_B_HUD]) / f,
				        (sub3d_stats.blk[SUB3D_B_STENCIL_W] - sp.blk[SUB3D_B_STENCIL_W]) / f,
				        (sub3d_stats.blk[SUB3D_B_POINTS] - sp.blk[SUB3D_B_POINTS]) / f,
				        (sub3d_stats.blk[SUB3D_B_VP] - sp.blk[SUB3D_B_VP]) / f,
				        (sub3d_stats.blk[SUB3D_B_FETCH] - sp.blk[SUB3D_B_FETCH]) / f,
				        (sub3d_stats.blk[SUB3D_B_BINDS] - sp.blk[SUB3D_B_BINDS]) / f,
				        (sub3d_stats.blk[SUB3D_B_BLEND] - sp.blk[SUB3D_B_BLEND]) / f,
				        (sub3d_stats.blk[SUB3D_B_QSLOT] - sp.blk[SUB3D_B_QSLOT]) / f,
				        (sub3d_stats.blk[SUB3D_B_VIEW] - sp.blk[SUB3D_B_VIEW]) / f,
				        sub3d_stats.last_vw, sub3d_stats.last_vh, sub3d_stats.last_gw, sub3d_stats.last_gh,
				        sub3d_stats.last_gsx, sub3d_stats.last_gsy, sub3d_stats.last_draws,
				        sub3d_stats.last_3d, sub3d_stats.last_runs, sub3d_stats.last_blk,
				        sub3d_reason_name[sub3d_stats.last_reason], sub3d_stats.last_movie);
				sp.groups = sub3d_stats.groups; sp.draws = sub3d_stats.draws; sp.ui = sub3d_stats.ui_draws;
				sp.seen = sub3d_stats.seen; sp.ok = sub3d_stats.ok; sp.cand = sub3d_stats.cand3d;
				memcpy(sp.fb, sub3d_stats.fallback, sizeof sp.fb);
				memcpy(sp.blk, sub3d_stats.blk, sizeof sp.blk);
			}
			{ uint64_t hs = od_stats.hud_scissor; double hss = od_stats.hud_scissor_saved; memset(&od_stats, 0, sizeof od_stats); od_stats.hud_scissor = hs; od_stats.hud_scissor_saved = hss; }   /* v95: hud-scissor cumulative, jangan terhapus reset overdraw per detik */
			last_log = now; frames = 0;
		} else if (!last_log) last_log = now;
	}
	if (stats) {
		fprintf(stderr, "    gpu stats: frame %llu: %u draws on the GPU (%llu indices), %u on the software path this frame, %u skipped (building), %u readbacks, tables %d shaders %d pipelines", (unsigned long long)gpu_frame_no, n_gpu_draws, (unsigned long long)n_gpu_indices, n_fallback, n_async_skips, n_readbacks, nshaders, npipelines); n_readbacks = 0; n_gpu_indices = 0; if (!hitch_log()) n_async_skips = 0;
		for (int i = 0; i < n_fallback_why; i++) fprintf(stderr, "%s %u %s", i ? "," : ":", fallback_why[i].n, fallback_why[i].why);
		fprintf(stderr, "\n    gpu time: %.1f ms = setup %.1f + vertex fetch %.1f (%u ring wraps) + shaders %.1f (%u built) + pipelines %.1f + vertex upload %.1f + texture binding %.1f (hash %.1f, upload %.1f [%u textures, %u as BC blocks], target sync %.1f, views %.1f) + scene target upload %.1f + pass %.1f + submit %.1f + other %.1f [map %.1f acquire %.1f]\n",
		        t_total / 1e3, t_setup / 1e3, t_vfetch / 1e3, n_vring_wraps, t_shader / 1e3, n_shader_builds, t_pipe / 1e3, t_vbuf / 1e3, t_bind / 1e3, t_texhash / 1e3, t_texup / 1e3, n_tex_uploads, n_tex_bc, t_tsync / 1e3, t_view / 1e3, t_scene_sync / 1e3, t_pass / 1e3, t_submit / 1e3, ((double)t_total - (double)(t_setup + t_vfetch + t_shader + t_pipe + t_vbuf + t_bind + t_scene_sync + t_pass + t_submit)) / 1e3, t_map / 1e3, t_acq / 1e3);   /* signed: the syncs at present/guest-write time are outside t_total */
		fprintf(stderr, "    gpu readbacks: %u pending, %.2f ms total fence wait (%.2f ms outside renderer lock before present)\n",
		        (unsigned)nreadbacks, t_readback_wait / 1e3, readback_prewait_us / 1e3);
		{	uint32_t wf = 0, wm = 0, wp = 0; gwatch_stats(&wf, &wm, &wp);   /* change detection (get_texture): its time is the "hash" bucket above */
			fprintf(stderr, "    gpu visibility: %u queries, %u SET tests answered visible unseen; %u notifications held for their counts (%u completed by the game's wait, %u by the poller)\n", n_vis_queries, n_vis_unknown, n_def, n_def_wait, n_def_poll);
			n_vis_queries = n_vis_unknown = 0; n_def = n_def_wait = n_def_poll = 0;
			if (n_ao) { fprintf(stderr, "    gpu ssao: %u scenes\n", n_ao); n_ao = 0; }
			if (n_hud_draws || t_hud) { fprintf(stderr, "    gpu hud: %u draws at their native shape (%.2f ms finding them)\n", n_hud_draws, t_hud / 1e3); n_hud_draws = 0; t_hud = 0; }
			fprintf(stderr, "    gpu uploads: decode %.2f ms, transfer buffers %.2f ms, command buffers %.2f ms\n", t_up_decode / 1e3, t_up_xfer / 1e3, t_up_submit / 1e3); t_up_decode = t_up_xfer = t_up_submit = 0;
			fprintf(stderr, "    gpu textures: %u binds, %u re-checked (%llu pages hashed), %u changed, %u new, %u moved, %u deferred to the next frame%s; watch %s: %u write faults, %u bracketed host writes, %u pages closed\n",
			        n_tex_binds, n_tex_checked, (unsigned long long)n_pages_hashed, n_tex_changed, n_tex_new, n_tex_moved, n_tex_deferred, n_tex_missed ? " -- WATCH MISSED WRITES" : "", gwatch_on() ? "on" : "off", wf, wm, wp);
			n_tex_binds = n_tex_checked = n_tex_changed = n_tex_new = n_tex_moved = n_tex_missed = n_tex_deferred = 0; n_pages_hashed = 0; }
		/* the scene command buffers (one copy pass + one render pass each) and why each batch was submitted */
		fprintf(stderr, "    gpu batch: %u draws in %u scene command buffers, %u render passes (%u FRAGCOLOR copies, %u narrowed, %u coalesced, %u additive, and %u view passes: %u hoisted to the head, %u in draw order, %u in their own command buffer; v25 view dst R32 %u RGBA32F %u), %u LDST windows placed, %u reused, flushed at", n_batch_draws, n_batch_cmd, n_batch_pass, n_batch_fetch, n_fetch_narrowed, n_fetch_coalesced, n_batch_additive, n_batch_views, n_views_hoisted, n_views_inorder, n_views_alone, n_view_r32, n_view_rgba32, n_ldst_new, n_ldst_reused);
		for (int i = 0; i < n_flush_why; i++) fprintf(stderr, "%s %s %u", i ? "," : "", flush_why[i].why, flush_why[i].n);
		fprintf(stderr, "\n");
		n_batch_additive = n_fetch_coalesced = n_ldst_new = n_ldst_reused = 0;
		n_batch_draws = n_batch_cmd = n_batch_pass = n_batch_fetch = n_fetch_narrowed = n_batch_views = n_views_hoisted = n_views_inorder = n_views_alone = 0; n_flush_why = 0; t_flush = 0;
		__atomic_store_n(&n_gpu_draws, 0, __ATOMIC_RELAXED); __atomic_store_n(&n_fallback, 0, __ATOMIC_RELAXED); n_fallback_why = 0; n_shader_builds = n_vring_wraps = 0; n_tex_uploads = n_tex_bc = 0; t_total = t_vfetch = t_texhash = t_texup = t_tsync = t_view = t_submit = t_shader = t_pipe = t_bind = t_setup = t_vbuf = t_pass = t_map = t_acq = t_scene_sync = 0;
	}
	{	/* Senran v36: bounded-memory instrumentation, one line a minute by default
		 * (RECOMP_MEM_LOG_SEC, 0 = off): RSS + table sizes + pipeline-cache file, so a
		 * long-session leak shows its slope before it crashes. No per-frame cost beyond
		 * a clock compare. */
		static int mem_sec = -1; static uint64_t mem_last;
		if (mem_sec < 0) { const char *e = getenv("RECOMP_MEM_LOG_SEC"); mem_sec = e && *e ? atoi(e) : 60; }
		if (mem_sec > 0) { const uint64_t now = SDL_GetTicksNS();
			if (!mem_last) mem_last = now - (mem_sec > 5 ? (uint64_t)(mem_sec - 5) * 1000000000ull : 0);   /* v84: first mem/mem2 pair at ~5 s, then every mem_sec */
			else if (now - mem_last >= (uint64_t)mem_sec * 1000000000ull) { mem_last = now;
				/* Senran v75: hand freed heap pages back to the OS once a mem
				 * tick (RECOMP_MEM_TRIM=0 off): strand/fiber churn frees into
				 * allocator caches otherwise retained, so RSS kept the
				 * high-water mark. Bionic has no malloc_trim: mallopt(M_PURGE)
				 * is its purge (API 28+, this build is 29); glibc malloc_trim.
				 * Delta + cost logged in the mem line. */
				double trim_mb = 0, trim_ms = 0;
				{
					static int trim_on = -1; if (trim_on < 0) { const char *e = getenv("RECOMP_MEM_TRIM"); trim_on = !(e && *e && *e == '0'); }
					if (trim_on) {
						long before_kb = -1, after_kb = -1;
						{ FILE *sf = fopen("/proc/self/status", "r"); if (sf) { char ln[128]; while (fgets(ln, sizeof ln, sf)) if (!strncmp(ln, "VmRSS:", 6)) { before_kb = atol(ln + 6); break; } fclose(sf); } }
						const uint64_t tt0 = SDL_GetTicksNS();
#if defined(__ANDROID__)
						mallopt(M_PURGE, 0);
#elif defined(__linux__)
						malloc_trim(0);
#endif
						trim_ms = (SDL_GetTicksNS() - tt0) / 1e6;
						{ FILE *sf = fopen("/proc/self/status", "r"); if (sf) { char ln[128]; while (fgets(ln, sizeof ln, sf)) if (!strncmp(ln, "VmRSS:", 6)) { after_kb = atol(ln + 6); break; } fclose(sf); } }
						if (before_kb >= 0 && after_kb >= 0) trim_mb = (before_kb - after_kb) / 1024.0;
					}
				}
				long rss_kb = -1;
				{ FILE *sf = fopen("/proc/self/status", "r"); if (sf) { char ln[128]; while (fgets(ln, sizeof ln, sf)) if (!strncmp(ln, "VmRSS:", 6)) { rss_kb = atol(ln + 6); break; } fclose(sf); } }
				struct stat pst; double pc_mb = vk_pcache_path[0] && !stat(vk_pcache_path, &pst) ? pst.st_size / 1048576.0 : -1;
				/* Senran v40: account the caches RSS was hiding -- texture cache
				 * (tex_bytes vs budget), render targets (colour+fetch+snap+mv+
				 * own_depth at render scale, lo at 1x), views, depth surfaces --
				 * so the next long session separates cache growth from a leak.
				 * Estimates from guest size x scale x kind bytes. */
				uint64_t tgt_b = 0, view_b = 0, dep_b = 0;
				for (int i = 0; i < ntargets; i++) { TargetEntry *x = &targets[i]; if (!x->color) continue;
					uint64_t px = (uint64_t)x->width * x->height * x->sx * x->sy / 16;
					tgt_b += px * kind_bytes(x->kind) * (1 + !!x->fetch_copy + !!x->snap + !!x->mv) + (x->own_depth ? px * 4 : 0) + (x->lo ? (uint64_t)x->width * x->height * kind_bytes(x->kind) : 0); }
				for (int i = 0; i < nviews; i++) view_b += views[i].bytes;
				for (int i = 0; i < MAXDEPTHG; i++) { DepthEntry *d = &depthsg[i]; const uint64_t px = (uint64_t)d->w * d->h * d->sx * d->sy / 16; if (d->tex) dep_b += px * 4; if (d->pre_z) dep_b += px * 4; if (d->pre_s) dep_b += px; }   /* v76: depths accounting includes preload scratch */
				{ /* v44: guest heap slope next to RSS -- heap_top (bump), malloc live/free (bins),
				   * kernel objects ever made: separates a guest leak from cache/GPU growth. */
				  extern uint32_t guest_heap_top(void);
				  extern void guest_malloc_stats(uint64_t *, uint64_t *, uint32_t *, uint32_t *);
				  extern int kernel_obj_count(void);
				  extern void kernel_obj_stats(int *, uint64_t *, uint64_t *, int *, int *, uint64_t *);
				  extern uint64_t kernel_fiber_count(void);
				  extern void kernel_fiber_stats(uint64_t *, uint64_t *, int *, int *, int *, uint64_t *);
				  extern void kernel_fiber_path_stats(uint64_t *, uint64_t *, uint64_t *, uint64_t *, uint64_t *, uint64_t *, int *);   /* v75 fibpath + v76 reuse/cached */
				  uint64_t ml_b, mf_b; uint32_t ml_n, mf_n; guest_malloc_stats(&ml_b, &mf_b, &ml_n, &mf_n);
				  /* v47: objlive/objdel/objrecy + per-kind creations (sema,mutex,lwmutex,lwcond,evf,kcond,sevent,rwlock,msgpipe,callback,timer)
				   * + fibers: proves whether deleted objects recycle and names any remaining churn kind. */
				  int ol_live, ol_free, ol_slabs; uint64_t ol_del, ol_recy, ol_kind[16];
				  kernel_obj_stats(&ol_live, &ol_del, &ol_recy, &ol_free, &ol_slabs, ol_kind);
				  /* v53: fiber recycling reverted -- fibrecy/fibq/fibdef must read 0 in the log
				   * (proof the kernel suspect is off); fiblive/fibslabs climb as in v48 */
				  uint64_t fb_created, fb_recy, fb_def; int fb_live, fb_q, fb_slabs;
				  kernel_fiber_stats(&fb_created, &fb_recy, &fb_live, &fb_q, &fb_slabs, &fb_def);
				  uint64_t fp_restart, fp_cross, fp_unparked, fp_init, fp_attach, fp_reuse; int fp_cached;
				  kernel_fiber_path_stats(&fp_restart, &fp_cross, &fp_unparked, &fp_init, &fp_attach, &fp_reuse, &fp_cached);
				  fprintf(stderr, "    gpu mem: frame %llu rss %.1f MB shaders %d/%d (evicted %u) pipelines %d (evicted %u) pipeline-cache %.2f MB textures %d %.1f/%.0f MB tex-evict %llu victims %llu calls %.2f ms targets %d %.1f MB views %d %.1f MB depths %.1f MB heap_top %#x (+%.1f MB) malloc live %.1f MB/%u free %.1f MB/%u nobjs %d objlive %d objdel %llu objrecy %llu objfree %d objslabs %d fibers %llu fiblive %d fibrecy %llu fibq %d fibslabs %d fibdef %llu objkinds %llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu fibpath %llu,%llu,%llu,%llu,%llu,%llu,%d auxfreed %.1f MB trim %.1f MB %.2f ms\n",
				        (unsigned long long)gpu_frame_no, rss_kb / 1024.0, nshaders, shader_cap(), n_shader_evictions, npipelines, n_pipe_evictions, pc_mb,
				        ntextures, tex_bytes / 1048576.0, tex_budget() / 1048576.0, (unsigned long long)n_tex_evict_total, (unsigned long long)n_tex_evict_calls, t_tex_evict_us / 1000.0, ntargets, tgt_b / 1048576.0, nviews, view_b / 1048576.0, dep_b / 1048576.0,
				        guest_heap_top(), (guest_heap_top() - 0x10000000u) / 1048576.0, ml_b / 1048576.0, ml_n, mf_b / 1048576.0, mf_n, kernel_obj_count(),
				        ol_live, (unsigned long long)ol_del, (unsigned long long)ol_recy, ol_free, ol_slabs, (unsigned long long)kernel_fiber_count(),
				        fb_live, (unsigned long long)fb_recy, fb_q, fb_slabs, (unsigned long long)fb_def,
				        (unsigned long long)ol_kind[1], (unsigned long long)ol_kind[2], (unsigned long long)ol_kind[3], (unsigned long long)ol_kind[4],
				        (unsigned long long)ol_kind[5], (unsigned long long)ol_kind[6], (unsigned long long)ol_kind[7], (unsigned long long)ol_kind[8],
				        (unsigned long long)ol_kind[9], (unsigned long long)ol_kind[10], (unsigned long long)ol_kind[11],
				        (unsigned long long)fp_restart, (unsigned long long)fp_cross, (unsigned long long)fp_unparked,
				        (unsigned long long)fp_init, (unsigned long long)fp_attach,
				        (unsigned long long)fp_reuse, fp_cached,
				        aux_freed_bytes / 1048576.0, trim_mb, trim_ms); }
				  { /* v83 RAM attribution: PSS/private/file/shmem + rings/batch/post-ring sizes */
				    long pss = -1, priv = -1, fileb = -1, shmem = -1;
				    FILE *sf2 = fopen("/proc/self/smaps_rollup", "r");
				    if (sf2) { char ln[160]; while (fgets(ln, sizeof ln, sf2)) {
				      if (!strncmp(ln, "Pss:", 4)) pss = atol(ln + 4);
				      else if (!strncmp(ln, "Private_Dirty:", 14)) priv = atol(ln + 14);
				      else if (!strncmp(ln, "Shared_Clean:", 13)) fileb = atol(ln + 13);
				      else if (!strncmp(ln, "Shared_Dirty:", 13)) shmem = atol(ln + 13); } fclose(sf2); }
				    fprintf(stderr, "    gpu mem2: pss %.1f MB private-dirty %.1f MB shared-clean %.1f MB shared-dirty %.1f MB rings %.1f MB (gpu+xfer) batch-cap %.1f MB merge-cand %llu/%llu draws\n",
				      pss / 1024.0, priv / 1024.0, fileb / 1024.0, shmem / 1024.0,
				      (double)(VRING_WORDS + IRING_WORDS + WRING_WORDS) * 8.0 / 1048576.0,
				      (double)batch.cap * sizeof(BatchDraw) / 1048576.0,
				      (unsigned long long)merge_cand_total, (unsigned long long)merge_draw_total);
				    { /* Senran v86 efficiency counters (cumulative): setup memo, window split, fetch/tex-trim/blended.
				         v88: log-only counters appended -- per-frame averages over the presents since the
				         last print of this line (first print: since start), then cumulative totals. */
				      UssePerfStats up; usse_perf_stats(&up);
				      uint64_t tsmp[3]; usse_typed_smp_stats(tsmp);   /* v90 log-only typed-forward/SMP per-build */
				      extern void post_window_stats(unsigned long long out[9]); unsigned long long pw[9]; post_window_stats(pw);
				      static uint64_t v88_prev[V88_N]; static uint64_t v88_prev_frame;
				      const uint64_t v88_frames = gpu_frame_no - v88_prev_frame;
				      const double vf = v88_frames ? (double)v88_frames : 1.0;
				      double d[V88_N]; for (int i = 0; i < V88_N; i++) d[i] = (double)(v88c[i] - v88_prev[i]) / vf;
				      const double fb_rej_fr = d[V88_FB_REJ_UNCLASS] + d[V88_FB_REJ_OWNBLEND] + d[V88_FB_REJ_KIND] + d[V88_FB_REJ_KEEPF16]
				                             + d[V88_FB_REJ_STENCIL] + d[V88_FB_REJ_OFF] + d[V88_FB_REJ_MODE];
				      const unsigned long long fb_rej_cum = (unsigned long long)(v88c[V88_FB_REJ_UNCLASS] + v88c[V88_FB_REJ_OWNBLEND] + v88c[V88_FB_REJ_KIND]
				                             + v88c[V88_FB_REJ_KEEPF16] + v88c[V88_FB_REJ_STENCIL] + v88c[V88_FB_REJ_OFF] + v88c[V88_FB_REJ_MODE]);
				      fprintf(stderr, "    gpu v91: usse-get %llu hash %.1f MB setup %llu memo %llu key %llu smp %llu prim %llu | window presents %llu fxaa %llu fetch %llu fused %llu cas %llu cas-dontcare %llu cache-hit %llu overlay %llu blend %llu | fetch full %llu dontcare %llu tex-trim evict %llu %.1f MB blended %llu smp %llu | v88/fr[last %llu fr] fetch-copy %.2f %.2fMpx req %.2f coal %.2f seg %.2f flush %.2f view %.2f %.2fMB shadow %.2f %.2fMB reuse %.2f %.2fMB fb-blend acc %.2f rej %.2f (unclass %.2f ownblend %.2f kind %.2f keepf16 %.2f stencil %.2f off %.2f mode %.2f) shadow-ident %.2f rej %.2f | v89cum fetch %llu %.1fMpx req %llu coal %llu seg %llu flush %llu view %llu %.1fMB shadow %llu %.1fMB reuse %llu %.1fMB fb acc %llu rej %llu (unclass %llu ownblend %llu kind %llu keepf16 %llu stencil %llu off %llu mode %llu) shadow-ident %llu rej %llu | v90 shadow pipe used %llu fallback %llu rej-reasons/fr off %.2f vfmt %.2f swz %.2f offset %.2f stride %.2f bpp %.2f msaa %.2f layout %.2f dims %.2f scale %.2f cum %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu | typed/build extract %llu insert %llu smp-emit %llu | v91 bind-memo hit %llu scan %llu serial %llu | v93 hud-scissor %llu saved %.1f Mpx\n",
				        (unsigned long long)up.get_calls, up.hash_bytes / 1048576.0, (unsigned long long)up.setup_calls, (unsigned long long)up.setup_memo,
				        (unsigned long long)up.key_calls, (unsigned long long)up.key_smp, (unsigned long long)up.key_prim,
				        pw[0], pw[1], pw[2], pw[3], pw[4], pw[5], pw[6], pw[7], pw[8],
				        (unsigned long long)n_fetch_full, (unsigned long long)n_fetch_dontcare,
				        (unsigned long long)n_tex_trim_evict, n_tex_trim_bytes / 1048576.0,
				        (unsigned long long)n_blended_draws, (unsigned long long)n_blended_smp,
				        (unsigned long long)v88_frames,
				        d[V88_FETCH_COPY], d[V88_FETCH_PX] / 1000000.0, d[V88_FETCH_REQ], d[V88_FETCH_COAL], d[V88_SCENE_SEG], d[V88_FLUSH],
				        d[V88_VIEW_PASS], d[V88_VIEW_BYTES] / 1048576.0, d[V88_SHADOW_PASS], d[V88_SHADOW_BYTES] / 1048576.0,
				        d[V88_SHADOW_REUSE], d[V88_SHADOW_REUSE_BYTES] / 1048576.0,
				        d[V88_FB_ACC], fb_rej_fr, d[V88_FB_REJ_UNCLASS], d[V88_FB_REJ_OWNBLEND], d[V88_FB_REJ_KIND],
				        d[V88_FB_REJ_KEEPF16], d[V88_FB_REJ_STENCIL], d[V88_FB_REJ_OFF], d[V88_FB_REJ_MODE], d[V89_SHADOW_IDENT], d[V89_SHADOW_IDENT_REJ],
				        (unsigned long long)v88c[V88_FETCH_COPY], v88c[V88_FETCH_PX] / 1000000.0,
				        (unsigned long long)v88c[V88_FETCH_REQ], (unsigned long long)v88c[V88_FETCH_COAL],
				        (unsigned long long)v88c[V88_SCENE_SEG], (unsigned long long)v88c[V88_FLUSH],
				        (unsigned long long)v88c[V88_VIEW_PASS], v88c[V88_VIEW_BYTES] / 1048576.0,
				        (unsigned long long)v88c[V88_SHADOW_PASS], v88c[V88_SHADOW_BYTES] / 1048576.0,
				        (unsigned long long)v88c[V88_SHADOW_REUSE], v88c[V88_SHADOW_REUSE_BYTES] / 1048576.0,
				        (unsigned long long)v88c[V88_FB_ACC], fb_rej_cum,
				        (unsigned long long)v88c[V88_FB_REJ_UNCLASS], (unsigned long long)v88c[V88_FB_REJ_OWNBLEND],
				        (unsigned long long)v88c[V88_FB_REJ_KIND], (unsigned long long)v88c[V88_FB_REJ_KEEPF16],
				        (unsigned long long)v88c[V88_FB_REJ_STENCIL], (unsigned long long)v88c[V88_FB_REJ_OFF],
				        (unsigned long long)v88c[V88_FB_REJ_MODE], (unsigned long long)v88c[V89_SHADOW_IDENT], (unsigned long long)v88c[V89_SHADOW_IDENT_REJ],
				        (unsigned long long)v88c[V90_SHADOW_PIPE_USED], (unsigned long long)v88c[V90_SHADOW_PIPE_FALLBACK],
				        d[V90_SHADOW_REJ0], d[V90_SHADOW_REJ0+1], d[V90_SHADOW_REJ0+2], d[V90_SHADOW_REJ0+3], d[V90_SHADOW_REJ0+4],
				        d[V90_SHADOW_REJ0+5], d[V90_SHADOW_REJ0+6], d[V90_SHADOW_REJ0+7], d[V90_SHADOW_REJ0+8], d[V90_SHADOW_REJ0+9],
				        (unsigned long long)v88c[V90_SHADOW_REJ0], (unsigned long long)v88c[V90_SHADOW_REJ0+1], (unsigned long long)v88c[V90_SHADOW_REJ0+2],
				        (unsigned long long)v88c[V90_SHADOW_REJ0+3], (unsigned long long)v88c[V90_SHADOW_REJ0+4], (unsigned long long)v88c[V90_SHADOW_REJ0+5],
				        (unsigned long long)v88c[V90_SHADOW_REJ0+6], (unsigned long long)v88c[V90_SHADOW_REJ0+7], (unsigned long long)v88c[V90_SHADOW_REJ0+8],
				        (unsigned long long)v88c[V90_SHADOW_REJ0+9],
				        (unsigned long long)tsmp[0], (unsigned long long)tsmp[1], (unsigned long long)tsmp[2],
				        (unsigned long long)n_bind_memo_hit, (unsigned long long)n_bind_memo_scan, (unsigned long long)bind_serial, (unsigned long long)od_stats.hud_scissor, od_stats.hud_scissor_saved / 1e6);
				      memcpy(v88_prev, v88c, sizeof v88_prev); v88_prev_frame = gpu_frame_no; } }
			} }
	}
	gpu_frame_no++;   /* textures are re-checked against guest memory from here on */
	tex_frame_clock[0] = tex_frame_clock[1]; tex_frame_clock[1] = tex_clock;
	if (gpu()) recipes_step();
	if (gpu()) {
		GfxTarget t = { base, 0, width, height, pitch, 0 };
		/* the display buffer as the game last rendered it: a U8U8U8U8 surface, plain or sRGB (the display scans out
		 * the bytes either way). get_target with the display's format 0 found only a plain one: Killzone renders its
		 * front end into an sRGB surface (RECOMP_SRGB=1), so present made a new, empty plain target over the same
		 * memory and every frame from the first logo to the level came out black */
		TargetEntry *e = 0;
		for (int i = 0; i < ntargets; i++) {
			TargetEntry *x = &targets[i];
			if (x->addr == base && x->color && x->width == pitch && x->height == height && x->type == 0 && (x->kind == TK_U8 || x->kind == TK_U8S) && (!e || x->gen > e->gen)) e = x;
		}
		if (e) e->used = ++target_clock; else e = get_target(&t);
		static const char *dump = (const char *)1; if (dump == (const char *)1) dump = getenv("RECOMP_GPU_DUMP_PRESENT");
		static int shots = -1; if (shots < 0) shots = getenv("RECOMP_SHOT") != 0;
		if (dump && e->color && (e->kind == TK_U8 || e->kind == TK_U8S) && (!shots || gfx_soft_shot_due())) {   /* (what the GPU drew last: a replay may have restored guest memory over it since); with RECOMP_SHOT, on the shot frames, "%u" in the path the frame */   /* RECOMP_GPU_DUMP_PRESENT=path: the frame at the render scale (guest memory and RECOMP_SHOT hold it at 1x), overwritten each present */
			target_sync_for_gpu(e);   /* (a frame rendered before a render scale change is only in guest memory) */
			uint32_t w = TSX(e, width), h = TSY(e, height), n = 4 * w * h;
			SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = n };
			SDL_GPUTransferBuffer *xb = SDL_CreateGPUTransferBuffer(gpu(), &xci);
			SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu()); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
			SDL_GPUTextureRegion src = { .texture = e->color, .w = w, .h = h, .d = 1 };
			SDL_GPUTextureTransferInfo dst = { .transfer_buffer = xb, .pixels_per_row = w, .rows_per_layer = h };
			SDL_DownloadFromGPUTexture(cp, &src, &dst); SDL_EndGPUCopyPass(cp);
			SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd); SDL_WaitForGPUFences(gpu(), true, &f, 1); SDL_ReleaseGPUFence(gpu(), f);
			const uint8_t *px = SDL_MapGPUTransferBuffer(gpu(), xb, false);
			char path[512]; snprintf(path, sizeof path, dump, (unsigned)gpu_frame_no);
			FILE *fo = fopen(path, "wb");
			if (fo && px) { fprintf(fo, "P6\n%u %u\n255\n", w, h); for (uint32_t i = 0; i < w * h; i++) fwrite(px + 4 * i, 1, 3, fo); }
			if (fo) fclose(fo);
			SDL_UnmapGPUTransferBuffer(gpu(), xb); SDL_ReleaseGPUTransferBuffer(gpu(), xb);
		}
		extern int window_active(void), window_gpu_direct_present(void); extern void window_present_gpu(void *tex, uint32_t w, uint32_t h, uint32_t src_w, int raw);
		static int no_gpu_present = -1; if (no_gpu_present < 0) no_gpu_present = getenv("RECOMP_GPU_NO_PRESENT") != 0;   /* RECOMP_GPU_NO_PRESENT=1: present through guest memory as before */
		/* an sRGB frame goes to the window as raw texels (a copy, not a blit) where the backend copies between the sRGB and
		 * plain forms of a format: Vulkan does. Through guest memory instead, Killzone's windowed frames each cost a download
		 * and a wait for the whole frame, and the window showed the 1x frame at any render scale (2026-10-26) */
		static int srgb_copy = -1; if (srgb_copy < 0) { const char *dv = SDL_GetGPUDeviceDriver(gpu()); srgb_copy = dv && !strcmp(dv, "vulkan"); }
		const int via_gpu = e->gpu_dirty && !gfx_soft_shot_due() && format == 0 && window_active() && window_gpu_direct_present() && !no_gpu_present && (e->kind != TK_U8S || srgb_copy);
		hist_record(base, e, TSX(e, width), TSY(e, height), via_gpu);
		{ const int m = __atomic_exchange_n(&hist_save_mark, 0, __ATOMIC_ACQ_REL); if (m) hist_save(m); }
		{ static long at = -2; if (at == -2) { const char *v = getenv("RECOMP_FRAME_HISTORY_SAVE_AT"); at = v ? atol(v) : -1; }   /* RECOMP_FRAME_HISTORY_SAVE_AT=frame: F5's save without a window (tests) */
		  extern uint64_t display_frames(void); if (at >= 0 && (long)display_frames() >= at) { at = -1; hist_save(0); } }
		{ static uint32_t lw, lp; if (width != lw || pitch != lp) { fprintf(stderr, "    window: display picture %ux%u pitch %u texture %ux%u\n", width, height, pitch, TSX(e, e->width), TSY(e, height)); lw = width; lp = pitch; } }
		if (via_gpu) {   /* (an sRGB-format frame would decode in a blit: copied raw on Vulkan, else it presents from its raw bytes below) */
			/* the frame goes to the window from the GPU texture: no fence wait, encode and re-upload
			 * per frame. Guest memory keeps the frame before this one until something reads it (a
			 * shot, a texture over it, a CPU write: each syncs first) */
			window_present_gpu(e->color, TSX(e, width), TSY(e, height), TSX(e, e->width), e->kind == TK_U8S); /* v38: src_w is pitch-wide texture, w is picture */ gfx_soft_skip_window = 1;
		} else if (!window_active() && !gfx_soft_shot_due() && format == 0 && present_nosync()) { /* headless default (2026-11-07): the frame stays on the GPU, as it does with a window; RECOMP_GPU_PRESENT_NOSYNC=0 presents through guest memory (a download and a wait per frame) */ }
		else { sync_why = "(present)"; target_sync_for_cpu(e); }   /* guest memory must hold what the GPU rendered before anything reads it below */
	}
	if (hitch_log() || metrics_costs_wanted()) {   /* this frame's first-use work and waits, for display.c's hitch line, the full overlay and the perflog counts; then the counters start the next frame (RECOMP_GPU_STATS, if also on, zeroed them above already: run one or the other). timers_collected records whether the t_* buckets were timed at all: perflog alone snapshots counts with timers off */
		GfxGpuFrameCosts c = { .draws = __atomic_load_n(&n_gpu_draws, __ATOMIC_RELAXED), .fallback = __atomic_load_n(&n_fallback, __ATOMIC_RELAXED), .shaders = n_shader_builds, .pipes = n_pipe_builds, .tex_uploads = n_tex_uploads, .tex_new = n_tex_new,
			.tgt_downloads = n_tgt_downloads, .readback_waits = n_readback_waits, .ring_waits = n_ring_waits, .flushes = n_batch_cmd,
			.t_total = t_total, .t_shader = t_shader, .t_xlate = t_shader_xlate, .t_msl = t_shader_msl, .t_compile = t_shader_compile, .t_pipe = t_pipe_build, .t_texup = t_texup, .t_tgt_download = t_tgt_download,
			.t_readback_wait = t_readback_wait, .t_ring_wait = t_ring_wait, .t_vfetch = t_vfetch, .t_tsync = t_tsync, .t_scene_sync = t_scene_sync, .t_vfetch_max = t_vfetch_max, .t_map = t_map, .shaders_cached = n_shader_cached, .skipped = n_async_skips,
			.t_setup = t_setup, .t_pipe_get = t_pipe, .t_vbuf = t_vbuf, .t_bind = t_bind, .t_texhash = t_texhash, .t_pass = t_pass, .t_submit = t_submit };
		for (int i = 0; i < n_fallback_why && i < 4; i++) { c.fb_why[i] = fallback_why[i].why; c.fb_n[i] = fallback_why[i].n; }
		c.nshaders = (uint32_t)nshaders; c.npipes = (uint32_t)npipelines;
		c.timers_collected = timing_on() != 0;
		last_costs = c;
		__atomic_store_n(&n_gpu_draws, 0, __ATOMIC_RELAXED); __atomic_store_n(&n_fallback, 0, __ATOMIC_RELAXED); n_fallback_why = 0; n_shader_builds = n_vring_wraps = 0; n_tex_uploads = n_tex_bc = 0; n_tex_new = 0; n_batch_cmd = 0;
		n_pipe_builds = n_tgt_downloads = n_readback_waits = n_ring_waits = 0; n_async_skips = 0;
		t_total = t_vfetch = t_texhash = t_texup = t_tsync = t_view = t_submit = t_shader = t_pipe = t_bind = t_setup = t_vbuf = t_pass = t_map = t_acq = t_scene_sync = 0;
		t_pipe_build = t_tgt_download = t_readback_wait = t_ring_wait = t_shader_xlate = t_shader_msl = t_shader_compile = t_vfetch_max = 0; n_shader_cached = 0;
	}
	/* RECOMP_SHOT, RECOMP_USSE_PROFILE and (unless done above) window_present all live in gfx_soft_present */
	gfx_soft_present(base, width, height, pitch, format);
	scene_queue_throttle_present();   /* v34: frame-boundary backlog drain, after the window present is submitted */
	{	/* RECOMP_RENDER_SCALE_SWITCH=frame:n,...: request scale n after that present -- F2 without a window, for tests */
		static const char *sw = (const char *)1; if (sw == (const char *)1) sw = getenv("RECOMP_RENDER_SCALE_SWITCH");
		for (const char *p = sw; p && *p; p += strcspn(p, ",") + (p[strcspn(p, ",")] != 0)) {
			unsigned long f = strtoul(p, 0, 10); const char *c = strchr(p, ':');
			if (c && f == gpu_frame_no) __atomic_store_n(&rscale_req, scale_quantize((float)atof(c + 1)), __ATOMIC_RELAXED);
		}
	}
	{	/* RECOMP_SETTINGS_SWITCH=frame:key=value,...: a setting changed after that present, as the menu would: an A/B inside one
		 * scripted run (fov 1 then 1.5 at the same spot) instead of two runs to the same frame */
		static const char *sw = (const char *)1; if (sw == (const char *)1) sw = getenv("RECOMP_SETTINGS_SWITCH");
		for (const char *p = sw; p && *p; p += strcspn(p, ",") + (p[strcspn(p, ",")] != 0)) {
			const unsigned long f = strtoul(p, 0, 10); const char *c = strchr(p, ':'), *eq = c ? strchr(c, '=') : 0; const size_t n = strcspn(p, ",");
			if (!c || !eq || eq >= p + n || f != gpu_frame_no) continue;
			char k[48], v[48]; snprintf(k, sizeof k, "%.*s", (int)(eq - c - 1), c + 1); snprintf(v, sizeof v, "%.*s", (int)(p + n - eq - 1), eq + 1);
			settings_set_str(k, v); fprintf(stderr, "    settings switch: frame %lu: %s = %s\n", f, k, v);
		}
	}
}
