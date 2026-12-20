/*
 * The player's cheats (CHEAT-01; the owner, 2026-11-16: "füge nun auch die Möglichkeit für Cheats hinzu"): a VitaCheat
 * cheat file (.psv, cheats.h) the player chose -- the launcher keeps it as the game's cheats.psv beside its settings.ini
 * (RECOMP_CHEATS=path another) -- and the cheats switched on, applied to the game's memory once per presented frame
 * (display.c), as the VitaCheat plugin does on a console.
 * Which are on: the game's own setting cheats_on, "1,4" (their places in the file, from 1); absent: the file's _V1
 * cheats. The launcher's Cheats page and the in-game menu (Game) switch them; a switch applies from the next frame.
 * A cheat writes only the game's memory (its images and the blocks it allocated), never into its code (no effect on a
 * recompiled game: such a cheat is marked unsupported, with the reason, in the log and on the menu).
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hle.h"
#include "settings.h"
#include "cheats.h"
#include "senran_cheats.h"   /* v113: built-in PCSE00787 1.00 cheats (proven offsets, guarded) */
#include "freebattle_session.h" /* v153: Mulai-only Free Battle scope */

extern volatile uint32_t display_pad_buttons;   /* (display.c) */
static CheatSet set;
static unsigned char *on, *was_on;   /* per cheat: switched on now / applied last frame */
static int loaded;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static char path_used[1024];

static int m_ok(void *c, uint32_t a, uint32_t n) {
	(void)c;
	if (a + n < a || a < 0x10000) return 0;
	uint32_t lo[65], hi[65]; const int k = guest_mem_ranges(lo, hi, 65);
	for (int i = 0; i < k; i++) if (a >= lo[i] && a + n <= hi[i]) return 1;
	return sysmem_block_holds(a, n);
}
static int m_code(void *c, uint32_t a) { (void)c; return guest_addr_is_code(a); }
static uint32_t m_rd(void *c, uint32_t a, int b) { (void)c; uint32_t v = 0; memcpy(&v, G(a), (size_t)b); return v; }
static void m_wr(void *c, uint32_t a, int b, uint32_t v) { (void)c; memcpy(G(a), &v, (size_t)b); }
static int m_seg(void *c, int mod, int seg, uint32_t *base) { (void)c; return guest_image_segment(mod, seg, base, 0); }

static void read_on(void) {   /* cheats_on, or the file's defaults */
	char v[1024];
	if (!settings_has("cheats_on")) { for (int i = 0; i < set.nc; i++) on[i] = (unsigned char)set.c[i].def_on; return; }
	memset(on, 0, (size_t)set.nc);
	settings_str("cheats_on", "", v, sizeof v);
	for (const char *p = v; *p; ) { const long k = strtol(p, (char **)&p, 10); if (k >= 1 && k <= set.nc) on[k - 1] = 1; while (*p && (*p < '0' || *p > '9')) p++; }
}
static void load(void) {
	loaded = 1;
	const char *e = getenv("RECOMP_CHEATS");
	snprintf(path_used, sizeof path_used, "%s", e && *e ? e : "cheats.psv");
	FILE *f = fopen(path_used, "rb"); if (!f) return;
	char *text = NULL; size_t n = 0, cap = 0, r; char buf[4096];
	while ((r = fread(buf, 1, sizeof buf, f)) > 0 && n < (4u << 20)) {
		if (n + r + 1 > cap) { cap = (n + r + 1) * 2; char *t = (char *)realloc(text, cap); if (!t) break; text = t; }
		memcpy(text + n, buf, r); n += r;
	}
	fclose(f);
	if (!text) return;
	text[n] = 0;
	const int k = cheats_parse(text, &set); free(text);
	if (k <= 0) { fprintf(stderr, "    cheats: %s holds no cheats Nativ can read\n", path_used); return; }
	on = (unsigned char *)calloc((size_t)k, 1); was_on = (unsigned char *)calloc((size_t)k, 1);
	if (!on || !was_on) { cheats_free(&set); return; }
	read_on();
	int non = 0; for (int i = 0; i < k; i++) non += on[i];
	fprintf(stderr, "    cheats: %d in %s, %d on\n", k, path_used, non);
}

/* v113 built-in cheats (senran_cheats.h): settings cheat_hp/cheat_sp/cheat_zeni,
 * default off, own-file keys. Layout guard: this importer's guest image must be
 * PCSE00787 1.00's (code 0x81000000, data 0x81408000; the pack binds the eboot
 * SHA-256) or nothing is written. Enabled/applied state is logged once per
 * change, never per frame. v127: HP/SP enabled but unapplied (Nelliel's
 * v119-v123 logs: only zeni ever applied) logs a throttled diagnostic
 * snapshot naming the failing guard -- once per 600 presented frames, so a
 * battle log shows the live cast chain without spamming. */
static int builtin_prev = -1, builtin_applied_logged, builtin_layout_logged, builtin_fb_prev = -1;
static uint64_t builtin_diag_at;
static const char *const builtin_why[] = {
	"ok", "no-obj", "obj-range", "bad-idx", "no-stored", "vt-range",
	"off-range", "base-range", "type", "hp-guard", "sp-guard"
};

/* v188: HP/SP hanya cast pemain manusia (param+aidata), musuh ditolak.
 * v131: full max HP/SP pemain selama Free Battle nyala hanya bila toggle
 * panel "HP/SP penuh" nyala (default nyala = v129/v130; mati = normal,
 * cheat HP/SP terpisah tetap berlaku untuk pemain, musuh tetap dikecualikan
 * selama Free Battle aktif). */
extern int senran_cast_registry_get(uint32_t *out, int max) __attribute__((weak));
static int registry_frame(CheatMem *m, int enabled, int fb_active, int hpsp_full, int player, int enemy, uint32_t *cast_out) {
	if (!senran_cast_registry_get) return 0;
	uint32_t bases[64]; int n = senran_cast_registry_get(bases, 64);
	int applied = 0;
	for (int i = 0; i < n; i++) {
		uint32_t base = bases[i];
		if (!m_ok(0, base + 0x1c, 4) || !m_ok(0, base + 0xa24, 0x14) ||
		    !m_ok(0, base + 0x628, 4) || !m_ok(0, base + 0xb84, 4)) continue;
		uint32_t type = m_rd(0, base + 0x1c, 4);
		int param = (int)m_rd(0, base + 0x628, 4);
		int aidata = m_rd(0, base + 0xb84, 4) != 0;
		(void)enemy;
		/* v188: hanya pemain manusia; musuh aidata!=0 selalu ditolak,
		 * termasuk mirror dan cheat SP terpisah. */
		if (!senran_cast_is_player((int)type, param, aidata, fb_active, player)) continue;
		int want_hp = (enabled & SENRAN_CHEAT_HP) || hpsp_full;
		int want_sp = (enabled & SENRAN_CHEAT_SP) || hpsp_full;
		SenranDiag d; memset(&d, 0, sizeof d);
		if (want_hp && senran_hp_sane(m, base, &d)) {
			if (senran_f32(d.hp_bits) < senran_f32(d.hp_max_bits)) m_wr(0, base + 0xa34, 4, d.hp_max_bits);
			applied |= SENRAN_CHEAT_HP; if (cast_out) *cast_out = base;
		}
		if (want_sp && senran_sp_sane(m, base, &d)) {
			int mx = d.scroll_max; if (hpsp_full && mx < 5) { mx = 5; m_wr(0, base + 0xa2c, 4, 5); }
			if (d.scroll < mx) m_wr(0, base + 0xa28, 4, (uint32_t)mx);
			m_wr(0, base + 0xa24, 4, SENRAN_SP_FULL_BITS);
			applied |= SENRAN_CHEAT_SP; if (cast_out) *cast_out = base;
		}
	}
	return applied;
}
static void builtin_frame(CheatMem *m, uint64_t frame) {
	const int enabled = (settings_int("cheat_hp", 0) ? SENRAN_CHEAT_HP : 0) |
	                    (settings_int("cheat_sp", 0) ? SENRAN_CHEAT_SP : 0) |
	                    (settings_int("cheat_zeni", 0) ? SENRAN_CHEAT_ZENI : 0);
	if (enabled != builtin_prev) {
		fprintf(stderr, "    cheats: built-in hp=%d sp=%d zeni=%d (PCSE00787 1.00)\n",
		        !!(enabled & SENRAN_CHEAT_HP), !!(enabled & SENRAN_CHEAT_SP), !!(enabled & SENRAN_CHEAT_ZENI));
		builtin_prev = enabled;
		builtin_applied_logged &= enabled;   /* a re-enabled cheat logs its first apply again */
	}
	/* v153: Terapkan/panel preference alone never activates HP/SP.
	 * Only the Mulai session snapshot does; manual missions use save
	 * values (separate built-in cheats still follow their own toggles). */
	const int fb_active = fb_session_active();
	const int fb_pref = fb_active ? fb_session_hpsp_full()
	                              : settings_int("freebattle_hpsp_full", 1);
	const int fb_full = senran_fb_hpsp_full(fb_active, fb_pref);
	const int fb_level = senran_fb_level_mode(fb_active ? fb_session_level_max()
	                              : settings_int("freebattle_level_max", 1));
	const int fb_practice = fb_active ? fb_session_practice()
	                              : settings_int("freebattle_practice", 0) != 0;
	const int fb_ai = senran_practice_ai(fb_active ? fb_session_ai()
	                              : settings_int("freebattle_ai", 2));
	const int fb_generation = fb_session_generation();
	const int fb_state = fb_active | (fb_pref << 1) | (fb_full << 2) |
	                     (fb_level << 3) | (fb_practice << 5) | (fb_ai << 6) |
	                     (fb_generation << 9);
	if (fb_state != builtin_fb_prev) {
		fprintf(stderr, "    cheats: freebattle session=%d generation=%d hp/sp-full pref=%d effective=%d "
		        "level-max=%d practice=%d ai=%d (v153 Mulai-only)\n",
		        fb_active, fb_generation, !!fb_pref, fb_full, fb_level, fb_practice, fb_ai);
		builtin_fb_prev = fb_state;
	}
	if (!enabled && !fb_full) return;
	uint32_t code_lo = 0, data_lo = 0;
	const int layout_ok = guest_image_segment(0, 0, &code_lo, 0) && code_lo == 0x81000000u &&
	                      guest_image_segment(0, 1, &data_lo, 0) && data_lo == 0x81408000u;
	if (!layout_ok) {
		if (!builtin_layout_logged) {
			fprintf(stderr, "    cheats: built-in disabled, guest layout code=%#x data=%#x is not PCSE00787 1.00\n", code_lo, data_lo);
			builtin_layout_logged = 1;
		}
		return;
	}
	uint32_t cast = 0;
	SenranDiag diag;
	int applied = senran_cheats_apply_diag(m, enabled, layout_ok, &cast, &diag);
	{ /* v129 registry cheat + Free Battle full max; v131 full max ikut toggle panel */
		const int fbp = fb_active ? fb_session_player() : settings_int("freebattle_player", 1);
		const int fbe = fb_active ? fb_session_enemy() : settings_int("freebattle_enemy", 15);
		uint32_t rcast = 0;
		const int rapp = registry_frame(m, enabled, fb_active, fb_full, fbp, fbe, &rcast);
		if (rapp) { applied |= rapp; if (rcast) cast = rcast; diag.slot = 99; diag.type = 1; }
	}
	const int fresh = applied & ~builtin_applied_logged;
	if (fresh) {
		fprintf(stderr, "    cheats: built-in applied hp=%d sp=%d zeni=%d cast=%#x slot=%d idx=%d type=%u\n",
		        !!(applied & SENRAN_CHEAT_HP), !!(applied & SENRAN_CHEAT_SP),
		        !!(applied & SENRAN_CHEAT_ZENI), cast, diag.slot, diag.idx, diag.type);
		builtin_applied_logged |= applied;
	}
	const int want = enabled & (SENRAN_CHEAT_HP | SENRAN_CHEAT_SP);
	if (want && (applied & want) != want &&
	    (!builtin_diag_at || frame - builtin_diag_at >= 600)) {
		builtin_diag_at = frame ? frame : 1;
		fprintf(stderr, "    cheats: built-in diag why=%s obj=%#x idx=%d slot=%d stored=%#x vt=%#x off=%d base=%#x type=%u hp=%08x/%08x frac=%08x scroll=%d/%d\n",
		        builtin_why[diag.why >= 0 && diag.why <= SENRAN_WHY_SP_GUARD ? diag.why : 0],
		        diag.obj, diag.idx, diag.slot, diag.stored, diag.vt, diag.off,
		        diag.base, diag.type, diag.hp_bits, diag.hp_max_bits,
		        diag.frac_bits, diag.scroll, diag.scroll_max);
	}
}

void cheats_frame(uint64_t frame) {
	pthread_mutex_lock(&lock);
	if (!loaded) load();
	CheatMem m = {0, m_ok, m_code, m_rd, m_wr, m_seg, display_pad_buttons};
	builtin_frame(&m, frame);
	for (int i = 0; i < set.nc; i++) {
		if (!on[i]) { if (was_on[i]) { cheat_restore(&set, i, &m); was_on[i] = 0; } continue; }
		if (set.c[i].note[0]) continue;   /* (unsupported: tried once, said once) */
		if (cheat_apply(&set, i, &m, !was_on[i]) < 0) fprintf(stderr, "    cheats: \"%s\" unsupported: %s\n", set.c[i].name, set.c[i].note);
		else if (!was_on[i]) fprintf(stderr, "    cheats: \"%s\" on\n", set.c[i].name);
		was_on[i] = 1;
	}
	pthread_mutex_unlock(&lock);
}

/* ---- the in-game menu's (overlay.cpp) */
int cheats_count(void) { pthread_mutex_lock(&lock); if (!loaded) load(); const int n = set.nc; pthread_mutex_unlock(&lock); return n; }
void cheats_get(int i, char *name, int nn, char *note, int nnote, int *is_on) {
	pthread_mutex_lock(&lock);
	if (i >= 0 && i < set.nc) {
		snprintf(name, (size_t)nn, "%s", set.c[i].name);
		snprintf(note, (size_t)nnote, "%s", set.c[i].note);
		*is_on = on[i];
	} else { name[0] = note[0] = 0; *is_on = 0; }
	pthread_mutex_unlock(&lock);
}
void cheats_set(int i, int is_on) {   /* the setting written too (the caller saves) */
	pthread_mutex_lock(&lock);
	if (i >= 0 && i < set.nc) {
		on[i] = is_on != 0;
		char v[1024] = ""; size_t at = 0;
		for (int k = 0; k < set.nc && at + 8 < sizeof v; k++) if (on[k]) at += (size_t)snprintf(v + at, sizeof v - at, at ? ",%d" : "%d", k + 1);
		settings_set_own("cheats_on", v);
		fprintf(stderr, "    cheats: \"%s\" switched %s\n", set.c[i].name, is_on ? "on" : "off");
	}
	pthread_mutex_unlock(&lock);
}
