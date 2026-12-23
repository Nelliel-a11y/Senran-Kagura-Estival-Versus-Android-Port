/*
 * Senran v91: negative target_view memo (gfx_gpu.c bind_unit).
 *
 * target_view() scans every colour target (<=32) and depth surface (32)
 * for every sampler bind of every draw to decide whether the texture
 * reads a render target's memory. For an ordinary guest texture the
 * answer is "no overlap" (best == dbest == 0 after the depth-format
 * filter) and it cannot change while the target/depth tables are
 * structurally unchanged: overlap depends only on the texture
 * descriptor (data/format/size/layout/mips -- tex_span) and the tables'
 * entries (addr/size/bpp, key/stride/fmt). Content generations, guest
 * writes and scene state do not create overlap where there was none,
 * and the negative path sets no sampled flags and builds no view.
 *
 * The memo therefore caches ONLY that negative answer, keyed by the
 * full descriptor plus a serial the caller bumps at every structural
 * change (target/depth entry create/repurpose/recreate, depth
 * fmt/type/ms change, target kind switch, render-scale change).
 * A hit skips the scan; get_texture() still runs its own per-frame
 * freshness/watch check afterwards, so texture content changes are
 * detected exactly as before. Positive resolutions (exact target,
 * colour/depth view, guest-memory sync) are never memoised: their
 * generation checks run on every bind as before.
 *
 * vc215-fix: scene begin no longer bumps the serial. It changed no
 * table structure by itself -- get_target/depth_entry_for below it
 * bump on actual create/repurpose/recreate -- but it invalidated
 * the memo every scene (~2.6 scenes/frame; vc215 G85 serial 5741,
 * 277035 scans vs 440038 hits), so the first bind of every texture
 * in every scene rescanned both tables. Audit of the remaining
 * mutations: idle release only removes overlap (a negative answer
 * stays negative; recreation bumps), apply_render_scale and the
 * target kind switch now bump explicitly, scene_region_read is
 * still evaluated fresh before every lookup (a snapshot read never
 * takes the memo), and the negative path's sampled-flag side
 * effect is empty by construction (no containing target).
 *
 * Direct-mapped, 2048 slots: a collision just evicts (next bind rescans
 * and re-stores). RECOMP_BIND_MEMO=0 in gfx_gpu.c disables it entirely.
 */
#ifndef BIND_MEMO_H
#define BIND_MEMO_H
#include <stdint.h>
#include <string.h>

#define BIND_MEMO_SLOTS 2048

typedef struct {
	uint64_t serial;             /* structural epoch; 0 = empty slot */
	uint32_t data, format;
	uint16_t width, height;
	uint8_t u_mode, v_mode;      /* layout + mip count: tex_span inputs */
	uint32_t dbest_fmt;          /* last_bind_info reproduction (filtered depth) */
} BindMemoEntry;

static inline uint32_t bind_memo_hash(uint64_t serial, uint32_t data, uint32_t format,
                                      uint16_t width, uint16_t height, uint8_t u_mode, uint8_t v_mode) {
	uint64_t h = serial * 0x9e3779b97f4a7c15ull;
	h ^= (uint64_t)data * 0xbf58476d1ce4e5b9ull;
	h ^= (uint64_t)format * 0x94d049bb133111ebull;
	h ^= ((uint64_t)width << 48) | ((uint64_t)height << 32) | ((uint32_t)u_mode << 8) | v_mode;
	h ^= h >> 29; h *= 0xbf58476d1ce4e5b9ull; h ^= h >> 32;
	return (uint32_t)h & (BIND_MEMO_SLOTS - 1);
}

/* 1: this descriptor was proven non-overlapping at this serial. */
static inline int bind_memo_lookup(const BindMemoEntry *tab, uint64_t serial, uint32_t data, uint32_t format,
                                   uint16_t width, uint16_t height, uint8_t u_mode, uint8_t v_mode,
                                   uint32_t *dbest_fmt) {
	if (!serial || !data) return 0;
	const BindMemoEntry *e = &tab[bind_memo_hash(serial, data, format, width, height, u_mode, v_mode)];
	if (e->serial != serial || e->data != data || e->format != format || e->width != width ||
	    e->height != height || e->u_mode != u_mode || e->v_mode != v_mode) return 0;
	if (dbest_fmt) *dbest_fmt = e->dbest_fmt;
	return 1;
}

static inline void bind_memo_store(BindMemoEntry *tab, uint64_t serial, uint32_t data, uint32_t format,
                                   uint16_t width, uint16_t height, uint8_t u_mode, uint8_t v_mode,
                                   uint32_t dbest_fmt) {
	if (!serial || !data) return;
	BindMemoEntry *e = &tab[bind_memo_hash(serial, data, format, width, height, u_mode, v_mode)];
	e->serial = serial; e->data = data; e->format = format;
	e->width = width; e->height = height; e->u_mode = u_mode; e->v_mode = v_mode;
	e->dbest_fmt = dbest_fmt;
}

#endif
