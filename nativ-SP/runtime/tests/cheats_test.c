/* cheats_test.c -- VitaCheat cheat files on a buffer standing in for guest memory (CHEAT-01, runtime/core/cheats.h).
 *
 * The contract: a .psv's cheats (_V0 off, _V1 on, comments/headers/Seg lines skipped, a BOM and CRLF read), and every
 * code type VitaCheat's wiki documents applied as written there: write, copy, compression, pointer write (levels 1-3),
 * pointer compression, pointer copy, data write (restored when switched off; refused into code), buttons, conditions
 * (=, <>, >, < at 8/16/32 bits), B2 module-relative addresses. A write outside the game's memory is skipped, a pointer
 * not set up yet writes nothing, an unknown code type marks the cheat unsupported.
 * Fail-before: cheats.h did not exist (does not compile).
 *
 * Run (WSL, from this folder):
 *   cc -O1 -g -Wall -I ../core cheats_test.c -o /tmp/cheats_test && /tmp/cheats_test
 */
#include <stdio.h>
#include <string.h>
#include "cheats.h"
#include "senran_cheats.h"   /* v113 built-in PCSE00787 1.00 cheats */

#define BASE 0x81000000u
#define SIZE 0x10000u
static uint8_t mem[SIZE];
static int fails, checks;
static void check(const char *what, int ok) { checks++; printf("%-74s %s\n", what, ok ? "ok" : "FAILED"); if (!ok) fails++; }

static int m_ok(void *c, uint32_t a, uint32_t n) { (void)c; return a >= BASE && a - BASE + n <= SIZE && a - BASE + n >= n; }
static int m_code(void *c, uint32_t a) { (void)c; return a >= BASE && a < BASE + 0x1000; }   /* (the first 4 KiB: "code") */
static uint32_t m_rd(void *c, uint32_t a, int b) { (void)c; uint32_t v = 0; memcpy(&v, mem + (a - BASE), b); return v; }
static void m_wr(void *c, uint32_t a, int b, uint32_t v) { (void)c; memcpy(mem + (a - BASE), &v, b); }
static int m_seg(void *c, int mod, int seg, uint32_t *base) { (void)c; if (mod != 0 || seg > 1) return 0; *base = seg ? BASE + 0x8000 : BASE; return 1; }
static CheatMem M = {0, m_ok, m_code, m_rd, m_wr, m_seg, 0};
static uint32_t r32(uint32_t a) { return m_rd(0, a, 4); }
static void w32(uint32_t a, uint32_t v) { m_wr(0, a, 4, v); }
static int find(CheatSet *s, const char *name) { for (int i = 0; i < s->nc; i++) if (!strcmp(s->c[i].name, name)) return i; return -1; }

/* v113: fake guest memory wide enough for the Senran addresses */
static uint8_t smem[0x940000];   /* 0x81000000..0x81940000 */
static int s_ok(void *c, uint32_t a, uint32_t n) { (void)c; return a >= 0x81000000u && a - 0x81000000u + n <= sizeof smem && a - 0x81000000u + n >= n; }
static int s_code(void *c, uint32_t a) { (void)c; return a >= 0x81000000u && a < 0x81408000u; }
static uint32_t s_rd(void *c, uint32_t a, int b) { (void)c; uint32_t v = 0; memcpy(&v, smem + (a - 0x81000000u), b); return v; }
static void s_wr(void *c, uint32_t a, int b, uint32_t v) { (void)c; memcpy(smem + (a - 0x81000000u), &v, b); }
static CheatMem SM = {0, s_ok, s_code, s_rd, s_wr, m_seg, 0};
static uint32_t sr32(uint32_t a) { return s_rd(0, a, 4); }
static void sw32(uint32_t a, uint32_t v) { s_wr(0, a, 4, v); }
static int run(CheatSet *s, const char *name) { int i = find(s, name); return i < 0 ? -2 : cheat_apply(s, i, &M, 1); }

static const char *file =
	"\xEF\xBB\xBF# PCSA00147 Freedom Wars\r\n"
	"# Version: 1.00\r\n"
	"\r\n"
	"_V0 Write 8 16 32\r\n"
	"$0000 81002000 000000AB\r\n"
	"$0100 81002002 0000BEEF\r\n"
	"$0200 81002004 3B9AC9FF #a trailing comment\r\n"
	"_V1 Copy\r\n"
	"$5200 81002010 81002004\r\n"
	"_V0 Compression\r\n"
	"$4201 81002100 00000063\r\n"
	"$0004 00000004 00000001\r\n"
	"_V0 Pointer 1\r\n"
	"$3201 81003000 00000010\r\n"
	"$3300 00000000 11111111\r\n"
	"_V0 Pointer 3\r\n"
	"$3203 81003004 00000008\r\n"
	"$3200 00000000 0000000C\r\n"
	"$3200 00000000 00000004\r\n"
	"$3300 00000000 33333333\r\n"
	"_V0 Pointer compression\r\n"
	"$7201 81003000 00000020\r\n"
	"$7701 00000000 00000005\r\n"
	"$0003 00000004 00000002\r\n"
	"_V0 Pointer copy\r\n"
	"$8201 81003000 00000040\r\n"
	"$8800 00000000 00000000\r\n"
	"$8601 81003000 00000044\r\n"
	"$8900 00000000 00000000\r\n"
	"_V0 Data write\r\n"
	"$A200 81002200 CAFEBABE\r\n"
	"_V0 Code write\r\n"
	"$A100 81000100 0000BF00\r\n"
	"_V0 Buttons L+R\r\n"
	"$C201 00000001 00000300\r\n"
	"$0200 81002300 00000001\r\n"
	"$0200 81002304 00000002\r\n"
	"_V0 Condition 16 equal\r\n"
	"$D101 81002400 00001234\r\n"
	"$0200 81002404 00000077\r\n"
	"_V0 Condition 32 less\r\n"
	"$DB01 81002408 00000010\r\n"
	"$0200 8100240C 00000088\r\n"
	"_V0 B2 data segment\r\n"
	"$B200 00000000 00000001\r\n"
	"$0200 00000500 000000B2\r\n"
	"_V0 B2 unknown module\r\n"
	"$B203 00000000 00000000\r\n"
	"$0200 00000500 000000B2\r\n"
	"Seg0:81000000-811F9188\r\n"
	"_V0 Outside memory\r\n"
	"$0200 90000000 00000001\r\n"
	"$0200 81002500 00000005\r\n"
	"_V0 Unknown type\r\n"
	"$E200 81002600 00000001\r\n";

int main(void) {
	CheatSet s = {0};
	check("the file reads: 16 cheats", cheats_parse(file, &s) == 16);
	check("names without their identifier, a comment line skipped", find(&s, "Write 8 16 32") == 0 && find(&s, "Copy") == 1);
	check("_V0 off, _V1 on", !s.c[0].def_on && s.c[1].def_on);
	check("a trailing '#' comment doesn't break the line", s.l[s.c[0].first + 2].b == 0x3B9AC9FF);
	check("a Seg0: note is not a code line", s.c[find(&s, "B2 unknown module")].n == 2);

	check("write: 8, 16 and 32 bits", run(&s, "Write 8 16 32") == 0 && mem[0x2000] == 0xAB && m_rd(0, 0x81002002, 2) == 0xBEEF && r32(0x81002004) == 0x3B9AC9FF);
	check("  the 8-bit write left its neighbour alone", mem[0x2001] == 0);
	check("copy: 32 bits from one address to another", run(&s, "Copy") == 0 && r32(0x81002010) == 0x3B9AC9FF);
	check("compression: 4 writes, address +4, value +1", run(&s, "Compression") == 0 && r32(0x81002100) == 0x63 && r32(0x81002104) == 0x64 && r32(0x8100210C) == 0x66 && r32(0x81002110) == 0);

	check("pointer 1, the pointer not set up yet: nothing written", run(&s, "Pointer 1") == 0 && r32(0x81004010) == 0);
	w32(0x81003000, 0x81004000);
	check("pointer 1: [base] + offset", run(&s, "Pointer 1") == 0 && r32(0x81004010) == 0x11111111);
	w32(0x81003004, 0x81005000); w32(0x81005008, 0x81006000); w32(0x8100600C, 0x81007000);
	check("pointer 3: three links followed", run(&s, "Pointer 3") == 0 && r32(0x81007004) == 0x33333333);
	check("pointer compression: 3 writes from the last offset, value +2", run(&s, "Pointer compression") == 0 &&
	      r32(0x81004020) == 5 && r32(0x81004024) == 7 && r32(0x81004028) == 9);
	w32(0x81004044, 0x5A5A5A5A);
	check("pointer copy: one chain's value into the other's", run(&s, "Pointer copy") == 0 && r32(0x81004040) == 0x5A5A5A5A);

	w32(0x81002200, 0x12345678);
	int dw = find(&s, "Data write");
	check("data write: written", cheat_apply(&s, dw, &M, 1) == 0 && r32(0x81002200) == 0xCAFEBABE);
	check("  applied again, still its value", cheat_apply(&s, dw, &M, 0) == 0 && r32(0x81002200) == 0xCAFEBABE);
	cheat_restore(&s, dw, &M);
	check("  switched off: the value before it is back", r32(0x81002200) == 0x12345678);
	m_wr(0, 0x81000100, 2, 0x4770);
	check("code write: refused, unsupported", run(&s, "Code write") == -1 && m_rd(0, 0x81000100, 2) == 0x4770);
	check("  its note says why", strstr(s.c[find(&s, "Code write")].note, "code") != NULL);

	M.pad = 0x100;
	check("buttons: L alone -> its one related line skipped, the line after it runs", run(&s, "Buttons L+R") == 0 && r32(0x81002300) == 0 && r32(0x81002304) == 2);
	M.pad = 0x300 | 0x4000;
	check("buttons: L+R held (and more) -> its related line runs", run(&s, "Buttons L+R") == 0 && r32(0x81002300) == 1 && r32(0x81002304) == 2);
	M.pad = 0;
	check("condition =, 16-bit, not met: skipped", run(&s, "Condition 16 equal") == 0 && r32(0x81002404) == 0);
	m_wr(0, 0x81002400, 2, 0x1234);
	check("condition =, 16-bit, met: its line runs", run(&s, "Condition 16 equal") == 0 && r32(0x81002404) == 0x77);
	w32(0x81002408, 0x20);
	check("condition <, 32-bit, not met (0x20 < 0x10)", run(&s, "Condition 32 less") == 0 && r32(0x8100240C) == 0);
	w32(0x81002408, 0x0F);
	check("condition <, 32-bit, met", run(&s, "Condition 32 less") == 0 && r32(0x8100240C) == 0x88);

	check("B2: addresses relative to module 0's data segment", run(&s, "B2 data segment") == 0 && r32(BASE + 0x8000 + 0x500) == 0xB2);
	check("B2 of a module the game hasn't: unsupported", run(&s, "B2 unknown module") == -1);
	check("a write outside the game's memory is skipped, the next one runs", run(&s, "Outside memory") == 0 && r32(0x81002500) == 5);
	check("an unknown code type: unsupported, nothing written", run(&s, "Unknown type") == -1 && r32(0x81002600) == 0);

	CheatSet t = {0};
	check("an empty file: no cheats", cheats_parse("# nothing\n\n", &t) == 0);
	check("code lines before any cheat are ignored", cheats_parse("$0200 81000000 00000001\n_V1 A\n$0200 81000004 00000002\n", &t) == 1 && t.c[0].n == 1);
	cheats_free(&t); cheats_free(&s);

	/* v113 built-in Senran cheats (senran_cheats.h) */
	{
		uint32_t cast = 0;
		/* nothing set up: no writes, nothing applied */
		check("builtin: empty memory applies nothing",
		      senran_cheats_apply(&SM, 7, 1, &cast) == 0 && cast == 0);
		check("builtin: wrong layout applies nothing",
		      senran_cheats_apply(&SM, 7, 0, &cast) == 0);
		/* zeni: header guard, then held at max */
		sw32(SENRAN_SAVE_BUF + 8, 2770);
		check("builtin zeni: no save header, not written",
		      !(senran_cheats_apply(&SM, SENRAN_CHEAT_ZENI, 1, 0) & SENRAN_CHEAT_ZENI) &&
		      sr32(SENRAN_SAVE_BUF + 8) == 2770);
		sw32(SENRAN_SAVE_BUF, SENRAN_SAVE_HEADER);
		check("builtin zeni: held at 9,999,999",
		      (senran_cheats_apply(&SM, SENRAN_CHEAT_ZENI, 1, 0) & SENRAN_CHEAT_ZENI) &&
		      sr32(SENRAN_SAVE_BUF + 8) == 9999999u);
		sw32(SENRAN_SAVE_BUF + 8, 0xFFFFFFFFu);
		check("builtin zeni: absurd value left alone",
		      !(senran_cheats_apply(&SM, SENRAN_CHEAT_ZENI, 1, 0) & SENRAN_CHEAT_ZENI) &&
		      sr32(SENRAN_SAVE_BUF + 8) == 0xFFFFFFFFu);
		/* player cast: obj -> idx 1 -> stored subobject -> offset-to-top base */
		const uint32_t obj = 0x81500000u, base = 0x81600000u, stored = base + 0x9b0, vt = 0x81200000u;
		sw32(SENRAN_PLAYER_OBJ, obj);
		sw32(obj + 0x26f4, 1);
		sw32(obj + 0x26d0 + 4, stored);
		sw32(stored, vt);
		sw32(vt - 0xc, (uint32_t)-0x9b0);
		sw32(base + 0x1c, 1);                    /* playable cast */
		sw32(base + 0xa30, 0x447a0000u);         /* HP max 1000.0f */
		sw32(base + 0xa34, 0x43c80000u);         /* HP 400.0f */
		sw32(base + 0xa24, 0x3f000000u);         /* gauge fraction 0.5f */
		sw32(base + 0xa28, 1);                   /* scroll 1 */
		sw32(base + 0xa2c, 5);                   /* scroll max 5 */
		check("builtin hp+sp: applied on the adjusted cast base",
		      senran_cheats_apply(&SM, SENRAN_CHEAT_HP | SENRAN_CHEAT_SP, 1, &cast) ==
		      (SENRAN_CHEAT_HP | SENRAN_CHEAT_SP) && cast == base);
		check("builtin hp: refilled to max bits", sr32(base + 0xa34) == 0x447a0000u);
		check("builtin sp: scroll full, fraction just under 1",
		      sr32(base + 0xa28) == 5 && sr32(base + 0xa24) == SENRAN_SP_FULL_BITS);
		/* dead cast is never revived */
		sw32(base + 0xa34, 0);
		check("builtin hp: dead cast not revived",
		      !(senran_cheats_apply(&SM, SENRAN_CHEAT_HP, 1, 0) & SENRAN_CHEAT_HP) &&
		      sr32(base + 0xa34) == 0);
		/* v127: active slot with a non-1 type is trusted only when BOTH
		 * field sets are sane (corroboration); insane SP blocks HP too */
		sw32(base + 0x1c, 2);
		sw32(base + 0xa34, 0x43c80000u);
		sw32(base + 0xa2c, 999);
		{
			SenranDiag dg;
			check("builtin: non-playable type + insane SP, nothing, why=type",
			      senran_cheats_apply_diag(&SM, SENRAN_CHEAT_HP | SENRAN_CHEAT_SP, 1, 0, &dg) == 0 &&
			      sr32(base + 0xa34) == 0x43c80000u && dg.why == SENRAN_WHY_TYPE && dg.type == 2);
		}
		sw32(base + 0xa2c, 5);
		check("builtin: active slot type!=1 but HP+SP both sane applies",
		      senran_cheats_apply(&SM, SENRAN_CHEAT_HP | SENRAN_CHEAT_SP, 1, 0) ==
		      (SENRAN_CHEAT_HP | SENRAN_CHEAT_SP) && sr32(base + 0xa34) == 0x447a0000u);
		sw32(base + 0x1c, 1);
		/* absurd SP max: guard blocks SP only */
		sw32(base + 0xa2c, 999);
		check("builtin sp: absurd scroll max blocked, hp still applies",
		      senran_cheats_apply(&SM, SENRAN_CHEAT_HP | SENRAN_CHEAT_SP, 1, 0) == SENRAN_CHEAT_HP);
		sw32(base + 0xa2c, 15);   /* v127: scroll max above v113's invented 10 */
		sw32(base + 0xa28, 3);
		check("builtin sp: scroll max 15 applies and refills",
		      (senran_cheats_apply(&SM, SENRAN_CHEAT_SP, 1, 0) & SENRAN_CHEAT_SP) &&
		      sr32(base + 0xa28) == 15);
		/* HP above max (buff): applied, never written down */
		sw32(base + 0xa34, 0x44fa0000u);   /* 2000.0f > max 1000.0f */
		check("builtin hp: above max applied, not reduced",
		      (senran_cheats_apply(&SM, SENRAN_CHEAT_HP, 1, 0) & SENRAN_CHEAT_HP) &&
		      sr32(base + 0xa34) == 0x44fa0000u);
		sw32(base + 0xa34, 0x43c80000u);
		/* v127: vtable in the data segment + offset-to-top -0x5000
		 * (both rejected by v113's invented guards) still resolve */
		{
			const uint32_t stored2 = base + 0x5000, vt2 = 0x81420000u;
			sw32(obj + 0x26d0 + 4, stored2);
			sw32(stored2, vt2);
			sw32(vt2 - 0xc, (uint32_t)-0x5000);
			check("builtin: data-segment vtable + off -0x5000 resolves",
			      senran_cheats_apply(&SM, SENRAN_CHEAT_HP | SENRAN_CHEAT_SP, 1, &cast) ==
			      (SENRAN_CHEAT_HP | SENRAN_CHEAT_SP) && cast == base);
			sw32(obj + 0x26d0 + 4, stored);
		}
		/* bad index: fn_81111702-style scan finds the type-1 slot */
		sw32(obj + 0x26f4, 9);
		check("builtin: bad player index, scan finds type-1 cast",
		      senran_cheats_apply(&SM, SENRAN_CHEAT_HP | SENRAN_CHEAT_SP, 1, &cast) ==
		      (SENRAN_CHEAT_HP | SENRAN_CHEAT_SP) && cast == base);
		/* no cast anywhere: diagnostic names the guard */
		sw32(obj + 0x26d0 + 4, 0);
		{
			SenranDiag dg;
			check("builtin: empty slots, why=bad-idx, nothing applied",
			      senran_cheats_apply_diag(&SM, SENRAN_CHEAT_HP | SENRAN_CHEAT_SP, 1, 0, &dg) == 0 &&
			      dg.why == SENRAN_WHY_BAD_IDX && dg.idx == 9 && dg.obj == obj);
		}
	}
	/* v131 Free Battle HP/SP penuh bisa on/off (senran_cheats.h): default
	 * pref nyala, efektif hanya saat Free Battle aktif, setting lama
	 * v129/v130 (fullmax tanpa active) tetap dianggap aktif. */
	check("fb hpsp: active+pref on = full (default v129/v130)",
	      senran_fb_hpsp_full(senran_fb_active(1, 1, 0), 1) == 1);
	check("fb hpsp: active+pref off = normal HP/SP",
	      senran_fb_hpsp_full(senran_fb_active(1, 1, 1), 0) == 0);
	check("fb hpsp: pref on but Free Battle off = no leak to normal missions",
	      senran_fb_hpsp_full(senran_fb_active(1, 0, 0), 1) == 0);
	check("fb hpsp: legacy v130 fullmax=1, no active key = still full",
	      senran_fb_hpsp_full(senran_fb_active(0, 0, 1), 1) == 1);
	check("fb hpsp: legacy fullmax=0, no active key = not active",
	      senran_fb_active(0, 0, 0) == 0);
	check("fb hpsp: explicit active=0 wins over stale legacy fullmax=1",
	      senran_fb_hpsp_full(senran_fb_active(1, 0, 1), 1) == 0);
	/* v132 level/stat maks + Practice AI (senran_cheats.h): indeks maks
	 * 49 (baris 50 tabel parameter nol, level-up menolak >= 0x31),
	 * mode default pemain, Practice menang untuk level musuh. */
	check("fb level: mode clamp (negatif=default pemain, besar=keduanya)",
	      senran_fb_level_mode(-3) == 1 && senran_fb_level_mode(0) == 0 &&
	      senran_fb_level_mode(1) == 1 && senran_fb_level_mode(9) == 2);
	check("practice ai: clamp 0..4",
	      senran_practice_ai(-1) == 0 && senran_practice_ai(2) == 2 &&
	      senran_practice_ai(9) == 4);
	check("v173 practice level: semua AI level asli, tidak diskala",
	      senran_practice_enemy_level(0, 30) == 30 &&
	      senran_practice_enemy_level(1, 30) == 30 &&
	      senran_practice_enemy_level(1, 4) == 4 &&
	      senran_practice_enemy_level(2, 17) == 17 &&
	      senran_practice_enemy_level(3, 17) == 17 &&
	      senran_practice_enemy_level(3, 40) == 40 &&
	      senran_practice_enemy_level(4, 17) == 17);
	check("v173 level-max Keduanya indeks49 semua AI, mode Pemain musuh asli",
	      senran_fb_init_level(1, 2, 1, 0, 1, 1, 1, 19, 1, 0) == 49 &&
	      senran_fb_init_level(1, 2, 1, 2, 1, 1, 1, 19, 1, 0) == 49 &&
	      senran_fb_init_level(1, 2, 1, 4, 1, 1, 1, 19, 1, 0) == 49 &&
	      senran_fb_init_level(1, 1, 1, 0, 1, 1, 1, 19, 1, 30) == -1 &&
	      senran_fb_init_level(1, 0, 1, 4, 1, 1, 1, 19, 1, 30) == -1);
	check("practice brain: wait Pasif3x Normal1 Agresif0.5 Maks0.25, engage 0.5/1/1.5/2",
	      senran_practice_brain_wait_permille(1) == 3000 &&
	      senran_practice_brain_wait_permille(2) == 1000 &&
	      senran_practice_brain_wait_permille(3) == 500 &&
	      senran_practice_brain_wait_permille(4) == 250 &&
	      senran_practice_brain_engage_permille(1) == 500 &&
	      senran_practice_brain_engage_permille(2) == 1000 &&
	      senran_practice_brain_engage_permille(3) == 1500 &&
	      senran_practice_brain_engage_permille(4) == 2000);
	/* v177 urutan persis log v176: gen1 Normal/Pasif armed saja
	 * (gate lama meleset), gen2 crash sebelum brain. Identitas
	 * SetAIData: musuh panel type1 param==enemy bukan pemain;
	 * pemain sama karakter ditolak; generation lama ditolak
	 * (tidak ada sisa Maks/Agresif); wait/engage berubah per
	 * mode, Normal permille 1000 = field asli tidak disentuh. */
	check("v177 identitas SetAIData musuh panel, pemain/zako/generation lama ditolak",
	      senran_practice_brain_identity(1, 1, 24, 24, 0) &&
	      senran_practice_brain_identity(1, 1, 18, 18, 0) &&
	      !senran_practice_brain_identity(1, 1, 1, 1, 1) &&
	      !senran_practice_brain_identity(1, 1, 23, 24, 0) &&
	      !senran_practice_brain_identity(1, 2, 24, 24, 0) &&
	      !senran_practice_brain_identity(0, 1, 24, 24, 0) &&
	      senran_practice_brain_identity_match(0x1000, 0x2000, 2, 0x1000, 0x2000, 2) &&
	      !senran_practice_brain_identity_match(0x1000, 0x2000, 3, 0x1000, 0x2000, 2) &&
	      !senran_practice_brain_identity_match(0x3000, 0x2000, 2, 0x1000, 0x2000, 2));
	check("v177 wait/engage per mode berubah, Normal asli",
	      senran_practice_brain_wait_permille(0) == 1000 &&
	      senran_practice_brain_wait_permille(1) > senran_practice_brain_wait_permille(2) &&
	      senran_practice_brain_wait_permille(3) < senran_practice_brain_wait_permille(2) &&
	      senran_practice_brain_wait_permille(4) < senran_practice_brain_wait_permille(3) &&
	      senran_practice_brain_engage_permille(1) < senran_practice_brain_engage_permille(2) &&
	      senran_practice_brain_engage_permille(4) > senran_practice_brain_engage_permille(3));
	check("v188 AI target absolut monoton + SP hanya pemain aidata0",
	      senran_practice_brain_wait_target(1)==120 && senran_practice_brain_wait_target(2)==60 &&
	      senran_practice_brain_wait_target(3)==30 && senran_practice_brain_wait_target(4)==15 &&
	      senran_practice_brain_engage_target(1)==8 && senran_practice_brain_engage_target(2)==12 &&
	      senran_practice_brain_engage_target(3)==17 && senran_practice_brain_engage_target(4)==25.5f &&
	      senran_cast_is_player(1,1,0,1,1) && !senran_cast_is_player(1,7,1,1,1) &&
	      senran_cast_is_player(1,0,0,1,0) && !senran_cast_is_player(1,0,1,1,0) &&
	      !senran_cast_is_player(2,1,0,1,1) && senran_cast_is_player(1,5,0,0,1) &&
	      !senran_cast_is_player(1,5,1,0,1));
	check("practice level: asli di luar rentang di-clamp dulu",
	      senran_practice_enemy_level(2, -5) == 0 &&
	      senran_practice_enemy_level(2, 99) == 49);
	/* pemain Ikaruga(1) param 1, musuh Miyabi(15) param 50 */
	check("fb level: pemain maks di mode Pemain/Keduanya, normal di mode Normal",
	      senran_fb_init_level(1, 1, 0, 2, 0, 1, 1, 1, 15, 12) == 49 &&
	      senran_fb_init_level(1, 2, 0, 2, 0, 1, 1, 1, 15, 12) == 49 &&
	      senran_fb_init_level(1, 0, 0, 2, 0, 1, 1, 1, 15, 12) == -1);
	check("fb level: musuh hanya maks di mode Keduanya",
	      senran_fb_init_level(1, 1, 0, 2, 1, 15, 50, 1, 15, 12) == -1 &&
	      senran_fb_init_level(1, 2, 0, 2, 1, 15, 50, 1, 15, 12) == 49);
	check("fb level: Free Battle mati = tidak bocor ke misi biasa",
	      senran_fb_init_level(0, 2, 1, 4, 0, 1, 1, 1, 15, 12) == -1 &&
	      senran_fb_init_level(0, 2, 1, 4, 1, 15, 50, 1, 15, 12) == -1);
	check("fb level: karakter lain/zako tidak di-maks-kan",
	      senran_fb_init_level(1, 2, 0, 2, 0, 7, 7, 1, 15, 12) == -1 &&
	      senran_fb_init_level(1, 2, 0, 2, 1, 7, 60, 1, 15, 12) == -1);
	check("fb level: pilihan pemain=musuh terbedakan param id",
	      senran_fb_init_level(1, 1, 0, 2, 0, 15, 15, 15, 15, 12) == 49 &&
	      senran_fb_init_level(1, 1, 0, 2, 1, 15, 50, 15, 15, 12) == -1);
	check("v169 Keduanya maks menang atas Practice untuk level musuh",
	      senran_fb_init_level(1, 2, 1, 0, 1, 15, 50, 1, 15, 30) == 49 &&
	      senran_fb_init_level(1, 2, 1, 3, 1, 15, 50, 1, 15, 12) == 49 &&
	      senran_fb_init_level(1, 2, 1, 0, 0, 1, 1, 1, 15, 12) == 49);
	check("v173 practice: semua AI level musuh asli di mode Normal",
	      senran_fb_init_level(1, 0, 1, 0, 1, 15, 50, 1, 15, 17) == -1 &&
	      senran_fb_init_level(1, 0, 1, 2, 1, 15, 50, 1, 15, 17) == -1 &&
	      senran_fb_init_level(1, 0, 1, 4, 1, 15, 50, 1, 15, 17) == -1);
	/* vc213 Naraku pl33 musuh mati instan level-max Keduanya:
	 * ai33/ai34 baris45-49 HP0, baris44 terkuat asli HP2500;
	 * cap musuh 33/34=44, pemain 33/34 tetap 49 (plNN baris49
	 * HP1500/1520), musuh lain tetap 49 (Ryofu pl31 regresi:
	 * ai31 placeholder baris49 HP2550, pl31 baris49 HP1500). */
	check("vc213 cap musuh pl33/pl34=44, lain 49",
	      senran_fb_enemy_level_cap(33) == 44 &&
	      senran_fb_enemy_level_cap(34) == 44 &&
	      senran_fb_enemy_level_cap(31) == 49 &&
	      senran_fb_enemy_level_cap(28) == 49 &&
	      senran_fb_enemy_level_cap(0) == 49);
	check("vc213 init level musuh 33/34 Keduanya=44, pemain 33/34=49, musuh Ryofu31=49",
	      senran_fb_init_level(1, 2, 1, 0, 1, 33, 33, 34, 33, 0) == 44 &&
	      senran_fb_init_level(1, 2, 1, 0, 1, 34, 34, 33, 34, 0) == 44 &&
	      senran_fb_init_level(1, 2, 1, 0, 0, 33, 33, 33, 34, 0) == 49 &&
	      senran_fb_init_level(1, 2, 1, 0, 0, 34, 34, 34, 33, 0) == 49 &&
	      senran_fb_init_level(1, 2, 1, 0, 1, 31, 31, 34, 31, 0) == 49 &&
	      senran_fb_init_level(1, 1, 1, 0, 1, 33, 33, 34, 33, 0) == -1);
	printf(fails ? "%d of %d checks FAILED\n" : "%d checks, all passed\n", fails ? fails : checks, checks);
	return fails != 0;
}
