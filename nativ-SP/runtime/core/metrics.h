/* metrics.c's public edge: who feeds it data and who reads it back. See metrics.c's own header
 * comment for the design (what each stat means, why it's computed where it is, the overlay font). */
#ifndef RECOMP_METRICS_H
#define RECOMP_METRICS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* gfx_dispatch.c: each gfx_begin_scene/draw/end_scene/present call's own wall-clock cost (its
 * LOCKED section) -- folded into the render-time total metrics_game_frame() harvests at the next
 * presented frame. metrics_add_scene/draw also count that call. metrics_set_backend records which
 * backend gfx_dispatch.c picked (0 soft, 1 gpu) -- fixed for the run, set once, read every tick. */
int metrics_on(void);   /* anything reading the numbers (a window, RECOMP_METRICS, RECOMP_OSD): the hooks' own gate */
void metrics_add_render(uint64_t us);
void metrics_add_scene(void);
void metrics_add_draw(void);
/* (DECKPERF-01) while costs are collected (metrics_costs_wanted): gfx_dispatch.c's timed entry points' wait for the renderer
 * lock (part of render time), and the window thread's hold of that lock (its present under it) -- performance log columns */
void metrics_add_lock_wait(uint64_t us);
void metrics_add_window_lock(uint64_t us);
void metrics_add_window_acquire(uint64_t us);   /* window.c: its swapchain acquire's wait (vsync, or a compositor's pacing) */
void metrics_set_backend(int gpu);
void metrics_set_render_scale(float n);   /* the GPU backend's internal resolution multiplier (1, 1.5, 2, ...; gfx_gpu.c RECOMP_RENDER_SCALE / F2), shown with the backend */

/* display.c: once per sceDisplaySetFrameBuf, i.e. once per real game frame -- rolls the renderer
 * accumulators above plus gfx_gpu.c's own GPU/software-fallback draw counts into "last frame"
 * stats, pushes a frame-time sample, and (so RECOMP_METRICS works with no window at all) may print
 * the stderr line. */
void metrics_game_frame(void);
uint32_t metrics_last_draws(void);   /* Senran v15: draws in the last presented frame (stall watchdog) */

/* Senran v82 Native 60: display.c's proof counters. guest_frames counts
 * sceDisplaySetFrameBuf calls (unique guest frames, never framegen blends or
 * window re-presents); dt_* are the values handed to frame_dt hooks;
 * *_capped count guest 2-vblank frame ticks shortened to one edge;
 * input_edges counts distinct vblank edges on which port 0 was read.
 * fallback: 0 none, 1 movie/cutscene held at 30. */
typedef struct {
	int requested, effective, fallback;
	uint64_t guest_frames, input_edges, dt_calls, setbuf_capped, vblank_capped;
	float guest_fps, frame_ms, dt_ms, edges;
	int64_t movie_age_frames;   /* -1: no decoded picture seen */
	uint64_t pace45_waits, pace45_resyncs;   /* Senran v90 Native 45 host pacing: sleeps taken, grid resyncs */
	float pace45_wait_ms, pace45_late_max_ms;   /* mean sleep, worst lateness past a deadline */
} DisplayNativeStats;
void display_native_stats(DisplayNativeStats *out);
int display_native60_requested(void);
int display_native_requested_rate(void);   /* Senran v90: requested 30 | 45 | 60 | 120 */
int display_native_fallback(void);         /* 1: movie fallback holds the guest at 30 */
int display_frame_rate_native(void);       /* effective Native 45/60 (not movie fallback) */

/* window.c: once per window-loop iteration that reached the swapchain -- window/present fps and
 * how long that iteration's own upload+blit took (excluding the vsync wait inside
 * SDL_WaitAndAcquireGPUSwapchainTexture, which isn't a cost); also pokes the same stderr gate as
 * metrics_game_frame, so a hung game thread still reports 0 fps instead of going silent. */
void metrics_window_frame(uint64_t blit_us);
/* fills buf (>=128 bytes recommended) with the title-bar line when it's next due (~2 Hz); returns
 * 0 (buf untouched) otherwise, so window.c only calls SDL_SetWindowTitle when there's something new */
int metrics_title(char *buf, int bufsz);

/* window.c's audio path: queued milliseconds summed over open ports, how many ports are open, and
 * a best-effort cumulative underrun count (a port whose stream already held less than one
 * buffer's worth when the next buffer arrived) */
void metrics_set_audio(uint32_t queued_ms, uint32_t ports, uint32_t underruns);

/* the on-screen overlay: F1's level (0 off, 1 basic FPS+frame time, 2 full) and its cycle;
 * RECOMP_OSD sets the start-up value. metrics_osd_composite alpha-blends the current overlay
 * bitmap onto `rgba` (tightly packed RGBA8, `stride_px` pixels per row, visible area w x h) at a
 * fixed corner margin -- real translucency against whatever is already there, drawn with this
 * module's own hand-authored bitmap font. Call it on a CPU buffer about to be uploaded to the
 * swapchain, for both present paths, AFTER the game frame is in it; never on guest memory. A cheap
 * no-op while the level is 0. */
int metrics_osd_level(void);
void metrics_osd_cycle(void);
void metrics_osd_set(int level);   /* the overlay menu's Performance page: a direct pick (0/1/2), same effect as cycling to it */
void metrics_osd_composite(uint8_t *rgba, uint32_t stride_px, uint32_t w, uint32_t h);
int metrics_osd_lines(char (*out)[40], int max);   /* the same overlay as text lines, for overlay.cpp's ImGui HUD (windowed: no composite, no GPU round trip) */

/* the last ~1.5s of game frames' fps (game_frame_stats' own number): for the overlay menu's
 * Performance page ("show fps"), which wants the figure as a plain double, not drawn into a bitmap */
double metrics_fps(void);

/* the full overlay's frame-time graph: the last ~1.5 s of game-frame durations in ms, oldest first, at most
 * `max`; returns how many were written */
int metrics_frame_times(float *ms, int max);

/* the full overlay's numbers in one copy, for overlay.cpp's HUD (read every present while the full level shows;
 * recomputed at most twice a second). A value this machine or backend does not give is negative: drawn as "-".
 * The machine's numbers (CPU, RAM, GPU) come from a sampler thread that runs only while the full level shows, at
 * 2 Hz: their OS calls take milliseconds (a GPU monitor's first open hundreds), so they never run on the game's or
 * the window's thread. */
#define METRICS_GRAPH 240
typedef struct {
	float fps, frame_ms_avg, frame_ms_max;   /* the game's frames over the last ~1.5 s */
	float low1_fps, low01_fps;               /* the fps of the slowest 1% / 0.1% of frames over the last 10 s; -1: under 100 frames */
	int nframes; float frame_ms[METRICS_GRAPH];   /* the graph: the newest game frames' durations, oldest first */
	float speed, window_fps;
	int native_requested, native_effective, native_fallback;   /* Senran v82: 30/60 requested vs effective; fallback 1 = movie */
	float native_dt_ms, native_edges;
	float render_ms, present_ms;             /* the renderer's CPU time in the last frame; the window's blit */
	float builds, build_ms, tex_uploads, waits_ms, skipped;   /* per frame over the last 0.5 s: shader + pipeline builds and their time, texture uploads, waits (target downloads, readbacks, ring wraps), draws skipped for an unfinished build; counts -1 on the software backend, build_ms/waits_ms -1 when per-draw timers were not collected (e.g. perflog alone) */
	int gpu_backend; float render_scale; unsigned scenes, draws, fallback;   /* render_scale 1.5 at Senran's 1440x816 */
	int machine;                             /* 1 once the sampler has delivered */
	float cpu_total_pct, cpu_game_pct;       /* the whole machine and this game, percent of all logical processors */
	int threads;                             /* this process's threads; 0 unknown (Windows) */
	float ram_used_mb, ram_total_mb, ram_game_mb;
	float gpu_pct, vram_used_mb, vram_total_mb, gpu_temp_c, gpu_power_w, gpu_clock_mhz;
	char cpu_name[64], gpu_name[96];
	unsigned audio_ms, audio_underruns;
} MetricsSnapshot;
void metrics_snapshot(MetricsSnapshot *out);
int metrics_sampler_running(void);   /* (tests) the machine sampler is alive */
void metrics_set_gpu_name(const char *name);   /* gfx_gpu.c, when it creates its device: the name the GPU monitor matches */
/* the 1% and 0.1% lows of n frame times (ms, any order; sorted in place) as fps: the fps of the fastest frame among
 * the slowest 1% (0.1%); -1 both under 100 frames */
/* the performance log (menu: Performance > Record a performance log; RECOMP_PERF_LOG=1): once a second a CSV line with
 * the numbers above, in <game folder>/perflog/perf-<date>-<time>.csv, a new file per run, capped at 8 MB. Only numbers
 * and the machine's own names (CPU, GPU, renderer, resolution): no game data, no paths. */
int metrics_perflog_on(void);
void metrics_perflog_set(int on);   /* the menu's toggle (the caller saves the setting "perf_log") */
int metrics_perflog_path(char *buf, int n);   /* "perflog/<file>" of the current file once it exists (0: none yet) */
/* Senran v99 stage 0/1 mapped-buffer counters (cumulative; metrics.c diffs
 * them per perf-CSV second). Bytes are actual guest->transfer memcpy and
 * transfer->GPU upload bytes by class; uniform = push-uniform count/bytes. */
typedef struct {
	uint64_t memcpy_vertex, memcpy_index, memcpy_ldst, memcpy_uniform;
	uint64_t upload_vertex, upload_index, upload_ldst, upload_uniform;
	uint64_t clean_reuse, clean_bytes, dirty, dirty_bytes;
	uint64_t small_count, small_bytes, large_count, large_bytes;
	uint64_t push_uniform_count, push_uniform_bytes;
	uint64_t cache_hit, cache_miss, cache_evict, cache_fallback;
	uint64_t hash_us, cache_upload_us;
	uint32_t cache_on, cache_entries, cache_kb, cache_budget_kb;
	uint64_t vtx_hit, vtx_miss, vtx_clean_bytes, vtx_hash_us, vtx_entries, vtx_kb; /* v102 stage 2 */
	uint64_t dedup_hit, dedup_bytes, dedup_cmp, dedup_cmp_us; /* v103 within-batch ring dedup */
	uint64_t gen_hit, gen_dirty, gen_hash_avoided_bytes; /* v105 guestwatch generation validation */
	uint64_t uniform_bda_hit, uniform_bda_fallback, uniform_bda_bytes_avoided, uniform_recording_us; /* v106 slim SA/tail uniform shadow (SDL opaque: no true BDA) */
	uint64_t protect_calls, protect_pages, false_dirty; /* v106 cache tuning */
} MappedBufferStats;
void gfx_gpu_mapped_stats(MappedBufferStats *out);
/* Senran v112 effects/shadow counters (cumulative; metrics.c diffs per second) */
typedef struct {
	uint64_t fx_effect_draws, fx_skipped, fx_thinned;
	uint64_t shadow_pass_skipped_draws, shadow_white_binds;
	uint32_t effects_mode, shadow_mode;   /* 0 full/native, 1 reduced/half, 2 off */
} FxShadowStats;
void gfx_gpu_fx_stats(FxShadowStats *out);
int metrics_costs_wanted(void);   /* cheap per-frame costs are wanted: the full overlay or the perflog (sampler, lock/window/acquire, counts, CSV) */
int metrics_timers_wanted(void);  /* per-draw CPU timers are wanted: only the full overlay (level 2), never the perflog alone */
void metrics_set_window_size(int w, int h);   /* overlay.cpp: the drawable size, for the log */
void metrics_lows(float *ms, int n, float *low1_fps, float *low01_fps);

#ifdef __cplusplus
}
#endif
#endif
