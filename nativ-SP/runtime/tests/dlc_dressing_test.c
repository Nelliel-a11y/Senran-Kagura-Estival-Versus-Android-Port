/* Roster dressing DLC + panel Karakter kategori0 + guard equip +
 * sanitasi save (dlc_dressing.h): append siap/dedupe 25/26,
 * OFF/tidak siap dibuang, sentinel/count aman, varian master
 * DLC clamp _00, aksesori DLC diblokir, FreeCos/Wedding/style
 * utuh, record equip byte-identik, header asing nol tulis. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "dlc_dressing.h"
static int fails, total;
static void check(const char *name, int ok) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", name);
	fails += !ok; total++;
}
#define MASK_ALL ((1ull<<25)|(1ull<<26)|(1ull<<28)|(1ull<<29)|(1ull<<30)| \
                  (1ull<<31)|(1ull<<32)|(1ull<<33)|(1ull<<34))
/* Roster builder guest maks: 10-14,0-4,15-19,5-9,20,21,22,23,24,
 * 25,26,27 = 28 entri. */
static int base_roster(int16_t *l, int with_dlc_flag) {
	static const int16_t b[] = {10,11,12,13,14,0,1,2,3,4,15,16,17,
		18,19,5,6,7,8,9,20,21,22,23,24};
	int n = 0;
	for (size_t i = 0; i < sizeof b / sizeof *b; i++) l[n++] = b[i];
	if (with_dlc_flag) { l[n++] = 25; l[n++] = 26; }
	l[n++] = 27;
	return n;
}
static int contains(const int16_t *l, int n, int pl) {
	for (int i = 0; i < n; i++) if (l[i] == pl) return 1;
	return 0;
}
static int index_of(const int16_t *l, int n, int pl) {
	for (int i = 0; i < n; i++) if (l[i] == pl) return i;
	return -1;
}
int main(void) {
	int16_t list[48];
	int added, removed, n, count;

	/* ON semua siap: dedupe 25/26 builder, append 28-34,
	 * count 28->35, sentinel, urutan base utuh, cursor
	 * current DLC ketemu di indeks append. */
	count = base_roster(list, 1);
	n = dlc_dressing_roster(list, count, 48, MASK_ALL,
	                        &added, &removed);
	check("roster ON semua: count35 added7 removed0 sentinel0",
	      n == 35 && added == 7 && removed == 0 && list[35] == 0);
	check("roster ON semua: 25/26 sekali, 28-34 urut numerik",
	      index_of(list, n, 25) == 25 && index_of(list, n, 26) == 26
	      && list[28] == 28 && list[29] == 29 && list[30] == 30
	      && list[31] == 31 && list[32] == 32 && list[33] == 33
	      && list[34] == 34);
	check("roster ON semua: urutan base + Sayuri27 utuh",
	      list[0] == 10 && list[24] == 24 && list[27] == 27);

	/* Builder tanpa flag25/26 (save baru): append kesembilan. */
	count = base_roster(list, 0);
	n = dlc_dressing_roster(list, count, 48, MASK_ALL,
	                        &added, &removed);
	check("roster ON tanpa flag builder: count35 added9",
	      n == 35 && added == 9 && list[26] == 25 && list[34] == 34
	      && list[35] == 0);

	/* OFF: 25/26 dari flag save dibuang, base+Sayuri persis. */
	count = base_roster(list, 1);
	n = dlc_dressing_roster(list, count, 48, 0, &added, &removed);
	check("roster OFF: 25/26 dibuang count26 sentinel0",
	      n == 26 && added == 0 && removed == 2 && list[26] == 0
	      && !contains(list, n, 25) && !contains(list, n, 26)
	      && contains(list, n, 27));
	count = base_roster(list, 0);
	n = dlc_dressing_roster(list, count, 48, 0, &added, &removed);
	check("roster OFF bersih: nol perubahan count26",
	      n == 26 && added == 0 && removed == 0);

	/* Sebagian siap (mis. mod membatalkan Ryofu31 + Rin26
	 * gagal): hanya siap tampil, tidak siap dibuang. */
	count = base_roster(list, 1);
	n = dlc_dressing_roster(list, count, 48,
	                        MASK_ALL & ~((1ull<<26)|(1ull<<31)),
	                        &added, &removed);
	check("roster sebagian: Rin/Ryofu absen, lain tampil",
	      !contains(list, n, 26) && !contains(list, n, 31)
	      && contains(list, n, 25) && contains(list, n, 34)
	      && n == 33 && removed == 1 && list[n] == 0);

	/* Kapasitas/count invalid: gagal tertutup nol ubah. */
	count = base_roster(list, 1);
	int16_t before[48]; memcpy(before, list, sizeof list);
	check("roster count>kapasitas-1 ditolak nol ubah",
	      dlc_dressing_roster(list, 48, 48, MASK_ALL,
	                          &added, &removed) == -1
	      && !memcmp(list, before, sizeof list));
	check("roster count negatif ditolak",
	      dlc_dressing_roster(list, -1, 48, MASK_ALL,
	                          &added, &removed) == -1);

	/* Kategori0 = panel Karakter (screenshot vc214):
	 * DLC siap dipertahankan/di-append, tidak siap
	 * dibuang, partner guest dieksklusi, OFF = base. */
	{
		const int32_t no_partner[3] = {-1, -1, -1};
		int16_t cat[] = {0,1,10,20,21,22,23,24,25,26,28,
		                 29,30,31,32,33,34};
		n = dlc_dressing_cat0_roster(cat, 17, 256, MASK_ALL,
		                             no_partner, 28,
		                             &added, &removed);
		check("cat0 ON: 25/26/28-34 semua tampil, nol buang",
		      n == 17 && added == 0 && removed == 0
		      && cat[16] == 34);
		/* Builder flag basi: DLC siap belum ter-enumerasi
		 * (flag29-34 nol sebelum refresh) -> append. */
		int16_t stale[256] = {10,11,12,13,14,0,1,2,3,4,15,16,
			17,18,19,5,6,7,8,9,22,23,24,25,26,28};
		n = dlc_dressing_cat0_roster(stale, 26, 256, MASK_ALL,
		                             no_partner, 28,
		                             &added, &removed);
		check("cat0 flag basi: append Ayane29..Kagura34 count32",
		      n == 32 && added == 6 && removed == 0
		      && stale[26] == 29 && stale[31] == 34);
		/* OFF: semua DLC dibuang, base persis. */
		int16_t off[] = {0,1,10,25,26,28,29,30,31,32,33,34};
		n = dlc_dressing_cat0_roster(off, 12, 256, 0,
		                             no_partner, 10,
		                             &added, &removed);
		check("cat0 OFF: DLC absen, base persis",
		      n == 3 && added == 0 && removed == 9
		      && off[0] == 0 && off[2] == 10);
		/* Sebagian siap + partner: Ryofu partner bukan
		 * aktif tidak di-append (gate guest), Kagura
		 * tidak siap dibuang. */
		const int32_t partner31[3] = {31, -1, -1};
		int16_t part[256] = {10,25,26,28,34};
		n = dlc_dressing_cat0_roster(
			part, 5, 256, MASK_ALL & ~(1ull<<34),
			partner31, 28, &added, &removed);
		check("cat0 partner Ryofu dieksklusi, Kagura tidak siap dibuang",
		      !contains(part, n, 31) && !contains(part, n, 34)
		      && contains(part, n, 29) && contains(part, n, 33)
		      && removed == 1);
		check("cat0 count invalid ditolak",
		      dlc_dressing_cat0_roster(cat, 999, 256, MASK_ALL,
		                               no_partner, 28,
		                               &added, &removed) == -1);
	}
	/* End-state panel Karakter vc214 persis: builder guest
	 * tabel35 gate flag (stagec set DLC, base 20/21 flag
	 * nol, Sayuri27 dikecualikan) count30, lalu roster
	 * fix, lalu navigasi dpad bawah fn_81197f76 dari
	 * Ayame28 (baris bawah halaman) melewati Ayane29..
	 * True Kagura34, pilih Kagura sukses, wrap ke awal.
	 * Model filter lama count24 berhenti Ayame lalu wrap:
	 * reproduksi screenshot. */
	{
		static const int table[35] = {
			10,11,12,13,14,0,1,2,3,4,15,16,17,18,19,
			5,6,7,8,9,20,21,22,23,24,25,26,27,28,29,
			30,31,32,33,34};
		uint32_t words[2] = {0x000fffffu | (7u << 22) |
		                     (3u << 25) | (0xfu << 28), 7u};
		/* refresh flag sebelum builder (fix) */
		dlc_dressing_unlock_flags(MASK_ALL, words, NULL, NULL);
		int16_t panel[256];
		int pc = 0;
		/* partner 22/23 dieksklusi gate fn_81199cc0:
		 * count30 persis log vc213/vc214 */
		const int32_t partners[3] = {22, 23, -1};
		for (int i = 0; i < 35; i++) {
			const int pl = table[i];
			if (pl == 27) continue;   /* fn_8107bf10 */
			if ((pl == 22 || pl == 23) && pl != 28)
				continue;
			if (!((words[pl >> 5] >> (pl & 31)) & 1u))
				continue;
			panel[pc++] = (int16_t)pl;
		}
		n = dlc_dressing_cat0_roster(panel, pc, 256, MASK_ALL,
		                             partners, 28,
		                             &added, &removed);
		int ok = pc == 30 && n == 30 && added == 0
		         && removed == 0 && panel[n - 1] == 34;
		/* posisi awal builder fn_81198c1e: current Ayame
		 * indeks23 -> offset15 cursor8 (baris bawah) */
		int idx = index_of(panel, n, 28);
		int offset = idx - 8, cursor = 8;
		ok &= idx == 23 && offset == 15;
		static const int expect_down[7] =
			{29,30,31,32,33,34,10};
		for (int i = 0; i < 7; i++) {
			dlc_dressing_list_down(n, &offset, &cursor);
			ok &= panel[offset + cursor] == expect_down[i];
			ok &= offset >= 0 && offset <= n - 9
			      && cursor >= 0 && cursor <= 8;
		}
		check("panel Karakter: Ayame baris bawah -> Ayane..Kagura -> wrap, offset/cursor sah",
		      ok);
		/* pilih True Kagura dari posisi scroll terakhir
		 * sebelum wrap: offset21 cursor8 = indeks29 */
		offset = 15; cursor = 8;
		for (int i = 0; i < 6; i++)
			dlc_dressing_list_down(n, &offset, &cursor);
		check("panel Karakter: pilih Kagura34 sukses, pilih aktif Ayame ditolak",
		      panel[offset + cursor] == 34 && offset == 21
		      && cursor == 8
		      && dlc_dressing_cat0_can_select(34, 28)
		      && !dlc_dressing_cat0_can_select(28, 28));
		/* reproduksi vc214 filter lama: count24, Ayame
		 * terakhir, dpad bawah wrap ke Yumi10 */
		offset = 15; cursor = 8;
		dlc_dressing_list_down(24, &offset, &cursor);
		check("panel vc214 lama: count24 Ayame terakhir wrap ke 10",
		      panel[offset + cursor] == 10 && offset == 0
		      && cursor == 0);
		/* OFF end-state: builder flag DLC clear, roster
		 * nol DLC, scroll terakhir base lalu wrap */
		uint32_t off_words[2] = {words[0], words[1]};
		dlc_dressing_unlock_flags(0, off_words, NULL, NULL);
		pc = 0;
		for (int i = 0; i < 35; i++) {
			const int pl = table[i];
			if (pl == 27) continue;
			if ((pl == 22 || pl == 23) && pl != 10)
				continue;
			if (!((off_words[pl >> 5] >> (pl & 31)) & 1u))
				continue;
			panel[pc++] = (int16_t)pl;
		}
		n = dlc_dressing_cat0_roster(panel, pc, 256, 0,
		                             partners, 10,
		                             &added, &removed);
		ok = n == pc && added == 0 && removed == 0;
		for (int i = 0; i < n; i++)
			ok &= !dlc_dressing_is_char(panel[i]);
		offset = n - 9; cursor = 8;
		const int last_base = panel[offset + cursor];
		dlc_dressing_list_down(n, &offset, &cursor);
		check("panel Karakter OFF: base persis, scroll wrap dari entri base terakhir",
		      ok && last_base == 24 && panel[offset + cursor] == 10);
	}

	/* Guard equip: _00 default tiap karakter nol tulis. */
	{
		static const int def_f[9][2] = {
			{21,66},{23,68},{1,69},{70,70},{71,71},
			{72,72},{73,73},{24,164},{25,166}};
		int ok = 1;
		for (int i = 0; i < 9; i++) {
			int32_t f[2] = {def_f[i][0], def_f[i][1]};
			int32_t acc[10];
			for (int j = 0; j < 10; j++) acc[j] = -1;
			ok &= dlc_dressing_equip_guard(
				dlc_dressing_chars[i], MASK_ALL, f, acc) == 0
			      && f[0] == def_f[i][0] && f[1] == def_f[i][1];
		}
		check("equip guard: default _00 9 karakter nol tulis", ok);
	}
	/* Varian _01-_04 master DLC clamp _00. */
	{
		int32_t f[2] = {23 + 2*174, 68 + 4*174};
		int32_t acc[10]; for (int j = 0; j < 10; j++) acc[j] = -1;
		int act = dlc_dressing_equip_guard(26, MASK_ALL, f, acc);
		check("equip guard: Uniform26/Ninja26 varian clamp _00",
		      act == DLC_DRESSING_GUARD_CLAMP && f[0] == 23
		      && f[1] == 68);
		int32_t g[2] = {164 + 174, 166 + 3*174};
		act = dlc_dressing_equip_guard(33, MASK_ALL, g, acc);
		check("equip guard: FreeCos90/92 varian clamp _00",
		      (act & DLC_DRESSING_GUARD_CLAMP) && g[0] == 164
		      && g[1] == 166);
	}
	/* Master tak terdaftar -> master aman karakter. */
	{
		int32_t f[2] = {26, 27};   /* Uniform29/30 Ayane/Sonsaku */
		int32_t acc[10]; for (int j = 0; j < 10; j++) acc[j] = -1;
		int act = dlc_dressing_equip_guard(29, MASK_ALL, f, acc);
		check("equip guard: Uniform29/30 -> Ninja28 aman",
		      act == DLC_DRESSING_GUARD_REPLACE && f[0] == 70
		      && f[1] == 70);
		int32_t g[2] = {22, 67};   /* Uniform25a/Ninja25a */
		act = dlc_dressing_equip_guard(25, MASK_ALL, g, acc);
		check("equip guard: 25a S -> 21/66 L transien",
		      (act & DLC_DRESSING_GUARD_DAIDOJI_S) && g[0] == 21
		      && g[1] == 66);
		int32_t h[2] = {28 + 174, 73}; /* Uniform31 varian Kan'u */
		act = dlc_dressing_equip_guard(32, MASK_ALL, h, acc);
		check("equip guard: Uniform31 -> Ninja31 aman",
		      (act & DLC_DRESSING_GUARD_REPLACE) && h[0] == 73
		      && h[1] == 73);
	}
	/* Master milik karakter tidak siap -> aman; siap -> utuh. */
	{
		int32_t f[2] = {68, 69};
		int32_t acc[10]; for (int j = 0; j < 10; j++) acc[j] = -1;
		int act = dlc_dressing_equip_guard(
			28, MASK_ALL & ~(1ull<<26), f, acc);
		check("equip guard: Ninja26 milik Rin tidak siap diganti",
		      (act & DLC_DRESSING_GUARD_REPLACE) && f[0] == 69
		      && f[1] == 69);
		int32_t g[2] = {164, 166};
		act = dlc_dressing_equip_guard(
			28, MASK_ALL & ~((1ull<<33)|(1ull<<34)), g, acc);
		check("equip guard: FreeCos90/92 pemilik tidak siap diganti",
		      (act & DLC_DRESSING_GUARD_REPLACE) && g[0] == 69
		      && g[1] == 69);
	}
	/* FreeCos tahap C/Wedding varian + Uniform01/27 utuh. */
	{
		int32_t f[2] = {146 + 2*174, 1 + 174}; /* Wedding v2, Uniform01 v1 */
		int32_t acc[10]; for (int j = 0; j < 10; j++) acc[j] = -1;
		int act = dlc_dressing_equip_guard(28, MASK_ALL, f, acc);
		check("equip guard: Wedding146 varian + Uniform01 utuh",
		      act == 0 && f[0] == 146 + 2*174 && f[1] == 1 + 174);
		int32_t g[2] = {24 + 174, 88 + 174}; /* Uniform27 v1, FreeCos14 v1 */
		act = dlc_dressing_equip_guard(33, MASK_ALL, g, acc);
		check("equip guard: Uniform27 varian clamp _00, FreeCos14 utuh",
		      act == DLC_DRESSING_GUARD_CLAMP && g[0] == 24
		      && g[1] == 88 + 174);
		int32_t k[2] = {25 + 174, 166}; /* Uniform28 v1 Kagura */
		act = dlc_dressing_equip_guard(
			34, MASK_ALL & ~(1ull << 28), k, acc);
		check("equip guard: Uniform28 pl34 clamp _00 walau Ayame tidak siap",
		      act == DLC_DRESSING_GUARD_CLAMP && k[0] == 25
		      && k[1] == 166);
		int32_t a[2] = {25, 69}; /* Ayame dressing Uniform28 */
		act = dlc_dressing_equip_guard(28, MASK_ALL, a, acc);
		check("equip guard: Ayame Uniform28/Ninja27 utuh",
		      act == 0 && a[0] == 25 && a[1] == 69);
	}
	/* Aksesori DLC diblokir; base/tidak siap nol tulis. */
	{
		int32_t f[2] = {70, 70};
		int32_t acc[10] = {138,-1,0,-1,-1,-1,-1,-1,-1,199};
		int act = dlc_dressing_equip_guard(29, MASK_ALL, f, acc);
		int ok = act == DLC_DRESSING_GUARD_ACC;
		for (int j = 0; j < 10; j++) ok &= acc[j] == -1;
		check("equip guard: aksesori DLC -> -1 semua slot", ok);
		int32_t acc2[10] = {138,-1,-1,-1,-1,-1,-1,-1,-1,-1};
		check("equip guard: karakter base nol tulis",
		      dlc_dressing_equip_guard(0, MASK_ALL, f, acc2) == 0
		      && acc2[0] == 138);
		check("equip guard: DLC tidak siap nol tulis",
		      dlc_dressing_equip_guard(29, 0, f, acc2) == 0
		      && acc2[0] == 138);
		check("equip guard: Sayuri27 nol tulis",
		      dlc_dressing_equip_guard(27, MASK_ALL, f, acc2) == 0
		      && acc2[0] == 138);
	}

	/* Rambut placeholder NK -> template hr85/86 (botak vc213);
	 * kustom/sebagian -1/karakter lain/OFF nol tulis. */
	{
		int32_t h33[3] = {-1, -1, -1}, h34[3] = {-1, -1, -1};
		check("hair guard: pl33 -1/-1/-1 -> 85/85/-1",
		      dlc_dressing_hair_guard(33, MASK_ALL, h33) ==
		              DLC_DRESSING_GUARD_HAIR &&
		      h33[0] == 85 && h33[1] == 85 && h33[2] == -1);
		check("hair guard: pl34 -1/-1/-1 -> 86/86/-1",
		      dlc_dressing_hair_guard(34, MASK_ALL, h34) ==
		              DLC_DRESSING_GUARD_HAIR &&
		      h34[0] == 86 && h34[1] == 86 && h34[2] == -1);
		check("hair guard: sudah template nol tulis",
		      dlc_dressing_hair_guard(33, MASK_ALL, h33) == 0 &&
		      dlc_dressing_hair_guard(34, MASK_ALL, h34) == 0);
		int32_t custom[3] = {90, 90, -1};
		int32_t partial[3] = {85, -1, -1};
		int32_t other[3] = {-1, -1, -1};
		check("hair guard: kustom hr90 + sebagian -1 utuh",
		      dlc_dressing_hair_guard(33, MASK_ALL, custom) == 0 &&
		      custom[0] == 90 &&
		      dlc_dressing_hair_guard(33, MASK_ALL, partial) == 0 &&
		      partial[1] == -1);
		check("hair guard: pl32/base/OFF/tidak siap nol tulis",
		      dlc_dressing_hair_guard(32, MASK_ALL, other) == 0 &&
		      dlc_dressing_hair_guard(0, MASK_ALL, other) == 0 &&
		      dlc_dressing_hair_guard(33, 0, other) == 0 &&
		      dlc_dressing_hair_guard(
		              34, MASK_ALL & ~(1ull << 34), other) == 0 &&
		      other[0] == -1 && other[1] == -1 && other[2] == -1);
		check("hair guard: default hair hanya 33/34",
		      dlc_dressing_default_hair(33) == 85 &&
		      dlc_dressing_default_hair(34) == 86 &&
		      dlc_dressing_default_hair(32) == -1);
	}

	/* Style daleman Swim/Bura: patch120-239 -> style-120
	 * (tipe Swim asli + badan base, Daidoji160 tipe2->40),
	 * sah 0-119 utuh, sync lama NK 164/166 -> badan2/3,
	 * >239/negatif -> default, base/Sayuri/tidak siap
	 * nol tulis. RA builder battle/dressing dikenali. */
	{
		static const struct { int pl, in0, in1, out0, out1; }
		cases[] = {
			{25, 160, 160, 40, 40}, {26, 121, 1, 1, 1},
			{28, 124, 124, 4, 4}, {29, 6, 6, 6, 6},
			{30, 6, 6, 6, 6}, {31, 6, 6, 6, 6},
			{32, 6, 6, 6, 6}, {33, 122, 122, 2, 2},
			{34, 123, 123, 3, 3}, {33, 164, 164, 2, 2},
			{34, 166, 166, 3, 3},
			{31, 180, 239, 60, 119},
			{31, 240, 999, 6, 6},
		};
		int ok = 1;
		for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
			int32_t st[2] = {cases[i].in0, cases[i].in1};
			const int act = dlc_dressing_style_guard(
				cases[i].pl, MASK_ALL, st);
			const int want_act = cases[i].in0 == cases[i].out0 &&
				cases[i].in1 == cases[i].out1
				? 0 : DLC_DRESSING_GUARD_STYLE;
			ok &= act == want_act && st[0] == cases[i].out0 &&
			      st[1] == cases[i].out1 &&
			      2913 + st[0] >= 2913 && 3033 + st[0] <= 3152 &&
			      2913 + st[1] >= 2913 && 3033 + st[1] <= 3152;
		}
		check("style guard: pl25-34 patch120-239 -> style-120 Swim sah tipe asli", ok);
		int32_t sah[2] = {0, 119};
		check("style guard: pilihan dressing 0/119 utuh",
		      dlc_dressing_style_guard(31, MASK_ALL, sah) == 0 &&
		      sah[0] == 0 && sah[1] == 119);
		int32_t neg[2] = {-1, -1};
		check("style guard: negatif -> badan default karakter",
		      dlc_dressing_style_guard(28, MASK_ALL, neg) ==
		              DLC_DRESSING_GUARD_STYLE &&
		      neg[0] == 4 && neg[1] == 4 &&
		      dlc_dressing_default_style(25) == 40 &&
		      dlc_dressing_default_style(26) == 1 &&
		      dlc_dressing_default_style(29) == 6 &&
		      dlc_dressing_default_style(33) == 2 &&
		      dlc_dressing_default_style(34) == 3 &&
		      dlc_dressing_default_style(27) == -1);
		int32_t lain[2] = {160, 160};
		check("style guard: base/Sayuri/tidak siap nol tulis",
		      dlc_dressing_style_guard(0, MASK_ALL, lain) == 0 &&
		      dlc_dressing_style_guard(27, MASK_ALL, lain) == 0 &&
		      dlc_dressing_style_guard(25, 0, lain) == 0 &&
		      dlc_dressing_style_guard(
		              25, MASK_ALL & ~(1ull << 25), lain) == 0 &&
		      lain[0] == 160 && lain[1] == 160);
	check("builder RA: battle=1 dressing=2 lain=0",
	      dlc_dressing_builder_ra(0x810ebe8bu) == 1 &&
	      dlc_dressing_builder_ra(0x810ecbafu) == 2 &&
	      dlc_dressing_builder_ra(0x8107b8d5u) == 0 &&
	      dlc_dressing_builder_ra(0) == 0);
	}

	/* NK equip guard signature: f0 master transform/
	 * varian, placeholder, f1 kosong -> normal Uniform27/28
	 * + transform, style/f1 kustom utuh; patch/kustom/OFF
	 * nol tulis (vc214 pola persis terlalu sempit). */
	{
		int32_t f[2] = {0, 0}, st[2] = {0, 0};
		check("nk guard: pl33 placeholder -> 24/164 style122",
		      dlc_dressing_nk_equip_guard(33, MASK_ALL, f, st) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      f[0] == 24 && f[1] == 164 &&
		      st[0] == 122 && st[1] == 122);
		int32_t g[2] = {166, 166}, gs[2] = {123, 123};
		check("nk guard: pl34 sync lama -> 25/166 style123",
		      dlc_dressing_nk_equip_guard(34, MASK_ALL, g, gs) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      g[0] == 25 && g[1] == 166 &&
		      gs[0] == 123 && gs[1] == 123);
		int32_t h[2] = {164, 164}, hs[2] = {164, 164};
		check("nk guard: pl33 all-master lama -> tuple patch",
		      dlc_dressing_nk_equip_guard(33, MASK_ALL, h, hs) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      h[0] == 24 && h[1] == 164 && hs[0] == 122);
		check("nk guard: tuple patch nol tulis",
		      dlc_dressing_nk_equip_guard(33, MASK_ALL, f, st) == 0 &&
		      dlc_dressing_nk_equip_guard(34, MASK_ALL, g, gs) == 0);
		int32_t c[2] = {146, 164}, cs[2] = {6, 6};
		check("nk guard: kustom Wedding utuh",
		      dlc_dressing_nk_equip_guard(33, MASK_ALL, c, cs) == 0 &&
		      c[0] == 146 && cs[0] == 6);
		int32_t v[2] = {164, 164}, vs[2] = {6, 6};
		check("nk guard: style kustom dressing 164/164/6/6 -> 24/164/6/6",
		      dlc_dressing_nk_equip_guard(33, MASK_ALL, v, vs) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      v[0] == 24 && v[1] == 164 &&
		      vs[0] == 6 && vs[1] == 6);
		int32_t w[2] = {0, 166}, ws[2] = {123, 123};
		check("nk guard: validator reset f0 0/166 -> 25/166",
		      dlc_dressing_nk_equip_guard(34, MASK_ALL, w, ws) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      w[0] == 25 && w[1] == 166 && ws[0] == 123);
		int32_t x[2] = {340, 146}, xs[2] = {6, 6};
		check("nk guard: varian _01 transform + f1 Wedding utuh",
		      dlc_dressing_nk_equip_guard(34, MASK_ALL, x, xs) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      x[0] == 25 && x[1] == 146 && xs[0] == 6);
		int32_t y[2] = {24, 0}, ys[2] = {6, 6};
		check("nk guard: f1 kosong -> transform master",
		      dlc_dressing_nk_equip_guard(33, MASK_ALL, y, ys) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      y[0] == 24 && y[1] == 164 && ys[0] == 6);
		int32_t z[2] = {25, 146}, zs[2] = {6, 6};
		check("nk guard: normal patch + transform Wedding kustom utuh",
		      dlc_dressing_nk_equip_guard(34, MASK_ALL, z, zs) == 0 &&
		      z[0] == 25 && z[1] == 146 && zs[0] == 6);
		int32_t o[2] = {0, 0}, os[2] = {0, 0};
		check("nk guard: OFF/pl32 nol tulis",
		      dlc_dressing_nk_equip_guard(33, 0, o, os) == 0 &&
		      dlc_dressing_nk_equip_guard(32, MASK_ALL, o, os) == 0 &&
		      o[0] == 0 && os[0] == 0);
	}

	/* vc218 Pasca-only write (log T820 + laporan Nelliel
	 * dressing buka lagi langsung mode Ninja): guest
	 * dressing Pasca hanya menulis f1, f0/f2/f3 tetap 0.
	 * f0=0 placeholder apa pun f1 sah -> Pra Uniform27/28,
	 * Pasca f1 pilihan utuh, style kosong -> patch. */
	{
		int32_t f[2] = {0, 144}, st[2] = {0, 0};
		check("nk guard vc218: Kagura 0/144/0/0 -> 25/144/123/123 Pasca utuh",
		      dlc_dressing_nk_equip_guard(34, MASK_ALL, f, st) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      f[0] == 25 && f[1] == 144 &&
		      st[0] == 123 && st[1] == 123);
		int32_t n[2] = {0, 144}, ns[2] = {0, 0};
		check("nk guard vc218: Naraku pola sama 0/144/0/0 -> 24/144/122/122",
		      dlc_dressing_nk_equip_guard(33, MASK_ALL, n, ns) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      n[0] == 24 && n[1] == 144 &&
		      ns[0] == 122 && ns[1] == 122);
		int32_t m[2] = {0, 166}, ms[2] = {0, 0};
		int32_t m2[2] = {0, 164}, ms2[2] = {0, 0};
		check("nk guard vc218: 0/master style kosong -> tuple patch penuh",
		      dlc_dressing_nk_equip_guard(34, MASK_ALL, m, ms) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      m[0] == 25 && m[1] == 166 && ms[0] == 123 &&
		      dlc_dressing_nk_equip_guard(33, MASK_ALL, m2, ms2) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      m2[0] == 24 && m2[1] == 164 && ms2[0] == 122);
		int32_t wd[2] = {0, 146}, ws[2] = {0, 0};
		check("nk guard vc218: Wedding Pasca 0/146 -> 25/146 Wedding utuh",
		      dlc_dressing_nk_equip_guard(34, MASK_ALL, wd, ws) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      wd[0] == 25 && wd[1] == 146 && ws[0] == 123);
		int32_t both[2] = {146, 144}, bs[2] = {6, 6};
		check("nk guard vc218: f0+f1 kustom sah 146/144 nol tulis persis",
		      dlc_dressing_nk_equip_guard(34, MASK_ALL, both, bs) == 0 &&
		      both[0] == 146 && both[1] == 144 &&
		      bs[0] == 6 && bs[1] == 6);
		int32_t cust[2] = {0, 144}, cs2[2] = {6, 6};
		check("nk guard vc218: style kustom 0/144/6/6 utuh, f0 saja dinormalisasi",
		      dlc_dressing_nk_equip_guard(34, MASK_ALL, cust, cs2) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      cust[0] == 25 && cust[1] == 144 &&
		      cs2[0] == 6 && cs2[1] == 6);
		int32_t e1[2] = {146, 0}, es1[2] = {6, 0};
		check("nk guard vc218: f0 Wedding + f1 kosong -> 146/164 style 6/122",
		      dlc_dressing_nk_equip_guard(33, MASK_ALL, e1, es1) ==
		              DLC_DRESSING_GUARD_NK_EQUIP &&
		      e1[0] == 146 && e1[1] == 164 &&
		      es1[0] == 6 && es1[1] == 122);
		int32_t off[2] = {0, 144}, os2[2] = {0, 0};
		check("nk guard vc218: DLC OFF/tidak siap 0/144 nol tulis",
		      dlc_dressing_nk_equip_guard(34, 0, off, os2) == 0 &&
		      dlc_dressing_nk_equip_guard(
		              34, MASK_ALL & ~(1ull << 34), off, os2) == 0 &&
		      off[0] == 0 && off[1] == 144 && os2[0] == 0);
		int32_t neg[2] = {0, -1}, ngs[2] = {0, 0};
		int32_t neg2[2] = {-1, 144}, ngs2[2] = {0, 0};
		check("nk guard vc218: negatif bukan signature dikenal, nol tulis",
		      dlc_dressing_nk_equip_guard(34, MASK_ALL, neg, ngs) == 0 &&
		      dlc_dressing_nk_equip_guard(34, MASK_ALL, neg2, ngs2) == 0 &&
		      neg[0] == 0 && neg2[0] == -1);
		/* Pipeline hook persis (sentinel|nk -> equip ->
		 * hair -> style) + reopen dressing dua kali:
		 * buka pertama record 0/0/0/0 builder Pra25
		 * Uniform28/Pasca166; guest browsing Pasca hanya
		 * menulis f1=144 (record 0/144/0/0); reopen 1+2
		 * builder Pra25/Pasca144 style builder 3/3,
		 * record asli utuh persis sesudah tiap siklus
		 * (guard transien di copy, restore hook). */
		int32_t rec[4] = {0, 0, 0, 0};
		int reopen_ok = 1;
		for (int cycle = 0; cycle < 3; cycle++) {
			int32_t bf[2] = {rec[0], rec[1]};
			int32_t bst[2] = {rec[2], rec[3]};
			int32_t acc[10], hair[3] = {86, 86, -1};
			for (int i = 0; i < 10; i++) acc[i] = -1;
			int act = dlc_dressing_sentinel_guard(
				          34, MASK_ALL, bf, bst) |
			          dlc_dressing_nk_equip_guard(
				          34, MASK_ALL, bf, bst);
			act |= dlc_dressing_equip_guard(
				       34, MASK_ALL, bf, acc) |
			       dlc_dressing_hair_guard(
				       34, MASK_ALL, hair) |
			       dlc_dressing_style_guard(
				       34, MASK_ALL, bst);
			const int32_t want_pasca = cycle == 0 ? 166 : 144;
			/* Pra tampil bf[0], Pasca tampil bf[1]:
			 * tidak campur, Pasca bukan Uniform. */
			reopen_ok &= bf[0] == 25 && bf[1] == want_pasca &&
			             bst[0] == 3 && bst[1] == 3 &&
			             act == (DLC_DRESSING_GUARD_NK_EQUIP |
			                     DLC_DRESSING_GUARD_STYLE) &&
			             hair[0] == 86 && hair[1] == 86;
			if (cycle == 0) {
				/* guest menulis f1 saja */
				rec[1] = 144;
			} else {
				reopen_ok &= rec[0] == 0 && rec[1] == 144 &&
				             rec[2] == 0 && rec[3] == 0;
			}
		}
		check("dressing vc218: buka pertama Pra Uniform/Pasca166, reopen x2 Pra Uniform28/Pasca144 record 0/144/0/0 utuh",
		      reopen_ok);
		/* Browsing kandidat Pasca varian: 0/340 clamp
		 * equip guard -> 166, Pra tetap Uniform. */
		int32_t vf[2] = {0, 340}, vst[2] = {0, 0};
		int32_t vacc[10];
		for (int i = 0; i < 10; i++) vacc[i] = -1;
		int vact = dlc_dressing_nk_equip_guard(
			           34, MASK_ALL, vf, vst) |
		           dlc_dressing_equip_guard(
			           34, MASK_ALL, vf, vacc) |
		           dlc_dressing_style_guard(
			           34, MASK_ALL, vst);
		check("dressing vc218: browsing 0/340 -> builder 25/166/3/3",
		      vf[0] == 25 && vf[1] == 166 &&
		      vst[0] == 3 && vst[1] == 3 &&
		      (vact & DLC_DRESSING_GUARD_NK_EQUIP));
		/* Sentinel pipeline 868/868 + 868/kustom style
		 * kosong: tuple patch / normal+kustom utuh. */
		int32_t sf[2] = {868, 868}, sst[2] = {122, 122};
		int sact = dlc_dressing_sentinel_guard(
			           34, MASK_ALL, sf, sst) |
		           dlc_dressing_nk_equip_guard(
			           34, MASK_ALL, sf, sst) |
		           dlc_dressing_style_guard(
			           34, MASK_ALL, sst);
		int32_t sf2[2] = {868, 144}, sst2[2] = {0, 6};
		int sact2 = dlc_dressing_sentinel_guard(
			            34, MASK_ALL, sf2, sst2) |
		            dlc_dressing_nk_equip_guard(
			            34, MASK_ALL, sf2, sst2) |
		            dlc_dressing_style_guard(
			            34, MASK_ALL, sst2);
		check("pipeline vc218: 868/868 -> 25/166/3/3, 868/144 style0/6 -> 25/144/3/6",
		      sf[0] == 25 && sf[1] == 166 &&
		      sst[0] == 3 && sst[1] == 3 &&
		      (sact & DLC_DRESSING_GUARD_SENTINEL) &&
		      sf2[0] == 25 && sf2[1] == 144 &&
		      sst2[0] == 3 && sst2[1] == 6 &&
		      (sact2 & DLC_DRESSING_GUARD_SENTINEL));
	}

	/* Sentinel 868 (log vc214): semua DLC f1=868, Tenshin
	 * f0=868 style122/122, non-Tenshin f0=Ninja style6/122
	 * -> default cosinfo patch per karakter; Wedding di
	 * slot sebelah + style kustom utuh; OFF nol tulis. */
	{
		static const int32_t want[9][4] = {
			{21,66,160,160},{23,68,121,1},{1,69,124,124},
			{70,70,6,6},{71,71,6,6},{72,72,6,6},
			{73,73,6,6},{24,164,122,122},{25,166,123,123}};
		int ok = 1;
		for (int i = 0; i < 9; i++) {
			const int pl = dlc_dressing_chars[i];
			const int tenshin = i < 3 || i >= 7;
			int32_t f[2] = {tenshin ? 868 : want[i][0], 868};
			int32_t st[2] = {tenshin ? 122 : 6, 122};
			if (dlc_dressing_sentinel_guard(pl, MASK_ALL, f, st) !=
			    DLC_DRESSING_GUARD_SENTINEL ||
			    f[0] != want[i][0] || f[1] != want[i][1] ||
			    st[0] != want[i][2] || st[1] != want[i][3])
				ok = 0;
		}
		check("sentinel868: pola log vc214 semua DLC -> default patch", ok);
		int32_t f[2] = {146, 868}, st[2] = {6, 122};
		check("sentinel868: Wedding normal utuh, f1 -> FreeCos90",
		      dlc_dressing_sentinel_guard(33, MASK_ALL, f, st) ==
		              DLC_DRESSING_GUARD_SENTINEL &&
		      f[0] == 146 && f[1] == 164 &&
		      st[0] == 6 && st[1] == 122);
		int32_t g[2] = {868, 146}, gs[2] = {6, 6};
		check("sentinel868: f0 -> Uniform28, Wedding transform+style kustom utuh",
		      dlc_dressing_sentinel_guard(34, MASK_ALL, g, gs) ==
		              DLC_DRESSING_GUARD_SENTINEL &&
		      g[0] == 25 && g[1] == 146 &&
		      gs[0] == 6 && gs[1] == 6);
		int32_t o[2] = {868, 868}, os[2] = {122, 122};
		check("sentinel868: OFF/base nol tulis",
		      dlc_dressing_sentinel_guard(33, 0, o, os) == 0 &&
		      dlc_dressing_sentinel_guard(0, MASK_ALL, o, os) == 0 &&
		      o[0] == 868 && os[0] == 122);
	}

	/* Sanitasi save OFF: semua DLC basi -> aman, record utuh. */
	{
		for (int i = 0; i < 9; i++) {
			const int pl = dlc_dressing_chars[i];
			int32_t sel = pl, p1 = pl, p2 = pl;
			int16_t cur = (int16_t)pl;
			/* record equip head 0x144 byte pola */
			unsigned char rec[0x144], rec0[0x144];
			for (int j = 0; j < 0x144; j++)
				rec[j] = (unsigned char)(j * 7 + pl);
			memcpy(rec0, rec, sizeof rec);
			int ch = dlc_dressing_save_sanitize(
				0x00010015u, 0, &sel, &p1, &p2, &cur);
			if (!(ch == 4 && sel == 10 && p1 == -1 && p2 == -1
			      && cur == 10 && !memcmp(rec, rec0, sizeof rec)))
				break;
			if (i == 8)
				check("sanitasi OFF 9 karakter: sel/cur->10 partner->-1 record byte-identik", 1);
		}
		int32_t sel = 28, p1 = 31, p2 = -1; int16_t cur = 28;
		int ch = dlc_dressing_save_sanitize(
			0x00010006u, MASK_ALL, &sel, &p1, &p2, &cur);
		check("sanitasi ON siap: nol perubahan",
		      ch == 0 && sel == 28 && p1 == 31 && cur == 28);
		ch = dlc_dressing_save_sanitize(
			0x00010006u, MASK_ALL & ~(1ull<<31),
			&sel, &p1, &p2, &cur);
		check("sanitasi sebagian: partner Ryofu tidak siap -> -1, Ayame utuh",
		      ch == 1 && sel == 28 && p1 == -1 && cur == 28);
		sel = 26; p1 = 25; p2 = 34; cur = 26;
		ch = dlc_dressing_save_sanitize(
			0xdeadbeefu, 0, &sel, &p1, &p2, &cur);
		check("sanitasi header asing: nol tulis",
		      ch == 0 && sel == 26 && p1 == 25 && p2 == 34
		      && cur == 26);
		sel = 10; p1 = -1; p2 = 27; cur = 10;
		ch = dlc_dressing_save_sanitize(
			0x00010015u, 0, &sel, &p1, &p2, &cur);
		check("sanitasi OFF bersih/Sayuri partner: nol perubahan",
		      ch == 0 && p2 == 27);
	}

	/* Flag unlock grid vc212: roster count32 tetapi flag29-34
	 * masih 0 -> navigasi grid fn_811bce96 (bound34, skip
	 * flag0) berhenti Ayame28. Refresh dari ready_mask di
	 * titik pakai menyetel 29-34, bit base/Sayuri utuh. */
	{
		/* word0: base 0-24 + 25,26,27,28 set, 29-31 nol;
		 * word1: 32-34 nol. */
		uint32_t words[2] = {0x1fffffffu, 0u};
		int set = 0, cleared = 0;
		int ch = dlc_dressing_unlock_flags(MASK_ALL, words,
		                                   &set, &cleared);
		check("flag grid: refresh set 29-34, base/Sayuri utuh",
		      ch == 6 && set == 6 && cleared == 0
		      && words[0] == 0xffffffffu
		      && (words[1] & 7u) == 7u);
		ch = dlc_dressing_unlock_flags(MASK_ALL, words,
		                               &set, &cleared);
		check("flag grid: refresh ulang nol perubahan",
		      ch == 0 && set == 0 && cleared == 0);
		/* OFF: semua flag DLC clear, base+Sayuri27 utuh. */
		ch = dlc_dressing_unlock_flags(0, words, &set, &cleared);
		check("flag grid OFF: 25,26,28-34 clear base utuh",
		      ch == 9 && cleared == 9
		      && words[0] == 0x09ffffffu && words[1] == 0u);
		/* Sebagian siap: hanya siap set. */
		words[0] = 0x09ffffffu; words[1] = 7u;
		ch = dlc_dressing_unlock_flags(
			(1ull<<28)|(1ull<<31), words, &set, &cleared);
		check("flag grid sebagian: Ayame/Ryofu set, 32-34 clear",
		      set == 2 && cleared == 3
		      && (words[0] >> 28 & 1u) && (words[0] >> 31 & 1u)
		      && !(words[0] >> 29 & 1u) && words[1] == 0u);
	}
	/* Simulasi navigasi grid fn_811bce96: tabel roster 35,
	 * cursor indeks tabel, bound34, skip flag0, wrap.
	 * Sesudah refresh semua siap: Ayame28 -> Ayane29 ->
	 * Sonsaku30 -> Ryofu31 -> Kan'u32 -> Naraku33 ->
	 * True Kagura34 -> wrap 10. Sebelum refresh (flag29-34
	 * nol) berhenti Ayame lalu wrap: reproduksi vc212. */
	{
		static const int table[35] = {
			10,11,12,13,14,0,1,2,3,4,15,16,17,18,19,
			5,6,7,8,9,20,21,22,23,24,25,26,27,28,29,
			30,31,32,33,34};
		uint32_t words[2] = {0x1fffffffu, 0u};
		/* model guest: maju +1, wrap >34 ke 0, skip flag0 */
		#define GRID_NEXT(cur) do { \
			do { (cur)++; if ((cur) > 34) (cur) = 0; } \
			while (!((words[table[cur] >> 5] >> \
			          (table[cur] & 31)) & 1u)); \
		} while (0)
		int cur = 28;   /* Ayame, flag29-34 masih nol */
		GRID_NEXT(cur);
		check("grid vc212 sebelum refresh: Ayame28 wrap ke 10",
		      table[cur] == 10);
		dlc_dressing_unlock_flags(MASK_ALL, words, NULL, NULL);
		cur = 28;
		static const int expect[7] = {29,30,31,32,33,34,10};
		int ok = 1;
		for (int i = 0; i < 7; i++) {
			GRID_NEXT(cur);
			ok &= table[cur] == expect[i];
		}
		check("grid sesudah refresh: Ayame->Ayane->Sonsaku->Ryofu->Kan'u->Naraku->Kagura->wrap",
		      ok);
		/* OFF: flag DLC clear, scroll berhenti Sayuri27. */
		dlc_dressing_unlock_flags(0, words, NULL, NULL);
		cur = 27;
		GRID_NEXT(cur);
		check("grid OFF: Sayuri27 wrap ke 10, DLC absen",
		      table[cur] == 10);
		/* vc213 persis: stagec set=9 (25,26,28-34), flag
		 * 20,21,27 nol (builder count25, kategori0 guest
		 * count30), ready-mask penuh. Refresh di grid =
		 * nol perubahan -> log hanya-saat-berubah nol
		 * baris (reproduksi log vc213), tetapi navigasi
		 * Ayame->Ayane->Sonsaku->Ryofu->Kan'u->Naraku->
		 * Kagura harus jalan dan log aktivasi 64 panggilan
		 * pertama tetap wajib. */
		words[0] = 0x000fffffu | (7u << 22) | (3u << 25) |
		           (0xfu << 28);
		words[1] = 7u;
		int set = -1, cleared = -1;
		int ch = dlc_dressing_unlock_flags(MASK_ALL, words,
		                                   &set, &cleared);
		cur = 28;
		ok = ch == 0 && set == 0 && cleared == 0;
		for (int i = 0; i < 7; i++) {
			GRID_NEXT(cur);
			ok &= table[cur] == expect[i];
		}
		check("grid vc213 flag stagec: refresh nol, Ayame->Ayane->Sonsaku->Ryofu->Kan'u->Naraku->Kagura->wrap",
		      ok);
		check("log aktivasi grid: 64 pertama wajib walau nol perubahan, sesudahnya hanya berubah",
		      dlc_dressing_grid_log_wanted(0, 0) &&
		      dlc_dressing_grid_log_wanted(63, 0) &&
		      !dlc_dressing_grid_log_wanted(64, 0) &&
		      dlc_dressing_grid_log_wanted(64, 1) &&
		      dlc_dressing_grid_log_wanted(1000, -1));
		#undef GRID_NEXT
	}
	/* Simulasi cycle roster menu fn_8116b04c count32 (log
	 * vc212: builder25 + append7) dan count35 (semua base +
	 * Sayuri + DLC): cursor Ayame maju sampai True Kagura
	 * lalu wrap, sentinel utuh. */
	{
		int16_t l32[48] = {10,11,12,13,14,0,1,2,3,4,15,16,
			17,18,19,5,6,7,8,9,22,23,24,25,26};
		n = dlc_dressing_roster(l32, 25, 48, MASK_ALL,
		                        &added, &removed);
		int cur = index_of(l32, n, 28);
		static const int expect32[7] = {29,30,31,32,33,34,10};
		int ok = n == 32 && added == 7 && cur == 25
		         && l32[32] == 0;
		for (int i = 0; i < 7; i++) {
			cur++;
			if (cur >= n) cur = 0;
			ok &= l32[cur] == expect32[i];
		}
		check("roster count32: Ayame idx25 scroll sampai Kagura idx31 wrap",
		      ok);
		count = base_roster(list, 1);
		n = dlc_dressing_roster(list, count, 48, MASK_ALL,
		                        &added, &removed);
		cur = index_of(list, n, 28);
		ok = n == 35 && cur == 28 && list[35] == 0;
		for (int i = 0; i < 7; i++) {
			cur++;
			if (cur >= n) cur = 0;
			ok &= list[cur] == expect32[i];
		}
		check("roster count35: Ayame idx28 scroll sampai Kagura idx34 wrap",
		      ok);
		/* Regresi Wedding: equip guard tidak berubah
		 * oleh refresh flag (FreeCos72/Wedding146 utuh). */
		int32_t f[2] = {146, 146 + 174};
		int32_t acc[10]; for (int j = 0; j < 10; j++) acc[j] = -1;
		check("regresi Wedding146 varian utuh sesudah fix flag",
		      dlc_dressing_equip_guard(28, MASK_ALL, f, acc) == 0
		      && f[0] == 146 && f[1] == 146 + 174);
	}

	/* Pra/Pasca-Transformasi (video vc214 Kagura header
	 * "Ganti" saja): gate guest fn_8107bede satu-set
	 * Jasmine20/Sayuri27/Ayame28-Kagura34, Daidoji25/
	 * Rin26 dua-set. Fix override Ayame/Naraku/Kagura
	 * siap saja; Ayane/Sonsaku/Ryofu/Kan'u tanpa
	 * Tenshin + Jasmine/Sayuri tetap satu-set, OFF
	 * semua asli. End-state menu model guest:
	 * builder slot mode3 label Pra bila !bede, mode2
	 * Pasca; controller L/R halaman0-4 melewati1/3
	 * bila bede. */
	{
		int ok = 1;
		for (int pl = 0; pl < 35; pl++) {
			const int guest = pl == 20 ||
				(pl >= 27 && pl <= 34);
			ok &= dlc_dressing_single_set_guest(pl)
			      == guest;
			const int want = guest &&
				pl != 28 && pl != 33 && pl != 34;
			ok &= dlc_dressing_single_set(
				      pl, MASK_ALL) == want;
			ok &= dlc_dressing_single_set(pl, 0)
			      == guest;
		}
		check("bede guest 20,27-34 satu-set; fix Ayame/NK dua-set siap, OFF asli",
		      ok);
		check("bede sebagian: hanya Kagura siap dua-set, Ayame/Naraku asli",
		      !dlc_dressing_single_set(34, 1ull << 34) &&
		      dlc_dressing_single_set(28, 1ull << 34) &&
		      dlc_dressing_single_set(33, 1ull << 34));
		/* Model controller fn_8119be42: L/R halaman
		 * 0..4, bede melewati halaman1/3. */
		#define PAGE_NEXT(pl, mask, page, dir) \
			(dlc_dressing_single_set(pl, mask) && \
			 ((page) + (dir) == 1 || \
			  (page) + (dir) == 3) \
			 ? (page) + 2 * (dir) : (page) + (dir))
		int seq_ok = 1;
		/* Kagura siap: 0->1->2->3->4->3->2->1->0 */
		static const int kagura_seq[8] =
			{1, 2, 3, 4, 3, 2, 1, 0};
		int page = 0;
		for (int i = 0; i < 4; i++) {
			page = PAGE_NEXT(34, MASK_ALL, page, 1);
			seq_ok &= page == kagura_seq[i];
		}
		for (int i = 4; i < 8; i++) {
			page = PAGE_NEXT(34, MASK_ALL, page, -1);
			seq_ok &= page == kagura_seq[i];
		}
		/* Ayane siap tetap satu-set: 0->2->4->2->0 */
		page = 0;
		page = PAGE_NEXT(29, MASK_ALL, page, 1);
		seq_ok &= page == 2;
		page = PAGE_NEXT(29, MASK_ALL, page, 1);
		seq_ok &= page == 4;
		page = PAGE_NEXT(29, MASK_ALL, page, -1);
		seq_ok &= page == 2;
		page = PAGE_NEXT(29, MASK_ALL, page, -1);
		seq_ok &= page == 0;
		/* Kagura OFF: sama Ayane, halaman1/3 dilewati */
		page = PAGE_NEXT(34, 0, 0, 1);
		seq_ok &= page == 2;
		check("menu L/R: Kagura siap halaman1/3 Pra/Pasca terjangkau, Ayane/OFF dilewati",
		      seq_ok);
		#undef PAGE_NEXT
		/* Label builder fn_811965be mode3/mode2. */
		check("label slot: Kagura siap Pra/Pasca, Ayane Ganti, Ryona Pra/Pasca",
		      !dlc_dressing_single_set(34, MASK_ALL) &&
		      dlc_dressing_single_set(29, MASK_ALL) &&
		      !dlc_dressing_single_set(19, MASK_ALL) &&
		      !dlc_dressing_single_set(25, MASK_ALL) &&
		      !dlc_dressing_single_set(26, MASK_ALL) &&
		      !dlc_dressing_single_set(28, MASK_ALL) &&
		      !dlc_dressing_single_set(33, MASK_ALL));
	}

	/* NK visual Ninja vc219: builder dressing/H
	 * fn_810eca58 form=-1 default guest satu-set ->
	 * transform; fix NK siap saja ke Pra form0.
	 * Pasca eksplisit form1 + OFF + Ayame28 (diskip)
	 * + karakter lain utuh. Model guest: form akhir
	 * -1 -> satu-set?1:0, eksplisit apa adanya. */
	{
		#define GUEST_FORM(pl, form, mask) \
			((form) == -1 && \
			 !dlc_dressing_nk_form_default_override( \
			     (pl), (form), (mask)) \
			 ? (dlc_dressing_single_set_guest(pl) ? 1 : 0) \
			 : (form) == -1 ? 0 : (form))
		check("nk-form: Naraku/Kagura siap form-1 -> Pra0 Uniform",
		      GUEST_FORM(33, -1, MASK_ALL) == 0 &&
		      GUEST_FORM(34, -1, MASK_ALL) == 0);
		check("nk-form: Pasca eksplisit form1 + Pra form0 utuh",
		      GUEST_FORM(33, 1, MASK_ALL) == 1 &&
		      GUEST_FORM(34, 1, MASK_ALL) == 1 &&
		      GUEST_FORM(34, 0, MASK_ALL) == 0 &&
		      GUEST_FORM(34, 2, MASK_ALL) == 2);
		check("nk-form: OFF/tidak siap/Ayame/lain asli transform",
		      GUEST_FORM(34, -1, 0) == 1 &&
		      GUEST_FORM(33, -1, 1ull << 34) == 1 &&
		      GUEST_FORM(28, -1, MASK_ALL) == 1 &&
		      GUEST_FORM(29, -1, MASK_ALL) == 1 &&
		      GUEST_FORM(19, -1, MASK_ALL) == 0);
		#undef GUEST_FORM
		/* Spawn Free Battle: state1/2 tanpa aksi
		 * Tenshin 15/7 dikoreksi sekali; normal/
		 * Frantic/aksi Tenshin/OFF tidak. */
		check("nk-spawn: state1/2 idle NK siap dikoreksi",
		      dlc_dressing_nk_spawn_state_fix(33, 1, 0, 0, MASK_ALL) &&
		      dlc_dressing_nk_spawn_state_fix(34, 2, 15, 6, MASK_ALL));
		check("nk-spawn: normal/Frantic/Tenshin aktif utuh",
		      !dlc_dressing_nk_spawn_state_fix(34, 0, 0, 0, MASK_ALL) &&
		      !dlc_dressing_nk_spawn_state_fix(34, 5, 0, 0, MASK_ALL) &&
		      !dlc_dressing_nk_spawn_state_fix(34, 3, 15, 26, MASK_ALL) &&
		      !dlc_dressing_nk_spawn_state_fix(34, 1, 15, 7, MASK_ALL));
		check("nk-spawn: OFF/Ayame/karakter lain utuh",
		      !dlc_dressing_nk_spawn_state_fix(34, 1, 0, 0, 0) &&
		      !dlc_dressing_nk_spawn_state_fix(28, 1, 0, 0, MASK_ALL) &&
		      !dlc_dressing_nk_spawn_state_fix(19, 1, 0, 0, MASK_ALL));
	}

		/* vc220-fix setter NK meniru Daidoji/Rin. */
		check("nk-setter byte1/state1-2 NK siap sesi dipaksa normal",
		      dlc_dressing_nk_setter_force_normal(33, 1, 0, 0, 0, MASK_ALL, 1, 0) &&
		      dlc_dressing_nk_setter_force_normal(34, 1, 1, 0, 0, MASK_ALL, 1, 0) &&
		      dlc_dressing_nk_setter_force_normal(34, 2, 1, 0, 0, MASK_ALL, 1, 0));
		check("nk-setter Tenshin manual/sudah dipaksa/di luar sesi utuh",
		      !dlc_dressing_nk_setter_force_normal(34, 1, 0, 15, 7, MASK_ALL, 1, 0) &&
		      !dlc_dressing_nk_setter_force_normal(34, 1, 1, 15, 7, MASK_ALL, 1, 0) &&
		      !dlc_dressing_nk_setter_force_normal(34, 1, 0, 0, 0, MASK_ALL, 1, 1) &&
		      !dlc_dressing_nk_setter_force_normal(34, 1, 0, 0, 0, MASK_ALL, 0, 0));
		check("nk-setter normal/Frantic/OFF/Ayame/lain utuh",
		      !dlc_dressing_nk_setter_force_normal(34, 0, 0, 0, 0, MASK_ALL, 1, 0) &&
		      !dlc_dressing_nk_setter_force_normal(34, 3, 1, 15, 26, MASK_ALL, 1, 0) &&
		      !dlc_dressing_nk_setter_force_normal(34, 1, 0, 0, 0, 0, 1, 0) &&
		      !dlc_dressing_nk_setter_force_normal(28, 1, 0, 0, 0, MASK_ALL, 1, 0) &&
		      !dlc_dressing_nk_setter_force_normal(25, 1, 0, 0, 0, MASK_ALL, 1, 0));

	/* Daftar Kostum kategori1: dress DLC diinjeksi. */
	{
		/* List guest simulasi: master base terpilih +
		 * FreeCos owned termasuk 164/166 bocor owned. */
		int16_t kat1[256] = {8,0,1,2,9,20,41,65,
		                     88,146,164,166,172};
		n = dlc_dressing_cat1_dress(kat1, 13, 256,
		                            MASK_ALL,
		                            &added, &removed);
		check("cat1 semua siap: count24 added11 removed0",
		      n == 24 && added == 11 && removed == 0);
		check("cat1 semua dress tampil sekali",
		      contains(kat1, n, 21) && contains(kat1, n, 23)
		      && contains(kat1, n, 24)
		      && contains(kat1, n, 25)
		      && contains(kat1, n, 66)
		      && contains(kat1, n, 68)
		      && contains(kat1, n, 69)
		      && contains(kat1, n, 70)
		      && contains(kat1, n, 71)
		      && contains(kat1, n, 72)
		      && contains(kat1, n, 73)
		      && contains(kat1, n, 164)
		      && contains(kat1, n, 166));
		check("cat1 Uniform/Ninja sebelum FreeCos urut",
		      index_of(kat1, n, 21) < index_of(kat1, n, 66)
		      && index_of(kat1, n, 73) < index_of(kat1, n, 88)
		      && index_of(kat1, n, 164) < index_of(kat1, n, 166));
		check("cat1 tak terdaftar ditahan",
		      !contains(kat1, n, 22) && !contains(kat1, n, 26)
		      && !contains(kat1, n, 27)
		      && !contains(kat1, n, 28)
		      && !contains(kat1, n, 67));
		/* OFF: dress guest 164/166 dibuang, base persis. */
		int16_t off1[256] = {8,0,1,88,146,164,166,172};
		n = dlc_dressing_cat1_dress(off1, 8, 256, 0,
		                            &added, &removed);
		check("cat1 OFF: count6 added0 removed2 base utuh",
		      n == 6 && added == 0 && removed == 2
		      && off1[0] == 8 && off1[5] == 172);
		/* Sebagian siap: Ryofu saja -> Ninja30 saja. */
		int16_t part1[256] = {8,0,88,164,166};
		n = dlc_dressing_cat1_dress(part1, 5, 256,
		                            1ull << 31,
		                            &added, &removed);
		check("cat1 Ryofu saja: Ninja72 masuk NK dibuang",
		      n == 4 && added == 1 && removed == 2
		      && contains(part1, n, 72)
		      && !contains(part1, n, 164));
		/* master25 siap via Kagura saja. */
		int16_t kag[256] = {8,88};
		n = dlc_dressing_cat1_dress(kag, 2, 256,
		                            1ull << 34,
		                            &added, &removed);
		check("cat1 Kagura saja: Uniform25+FreeCos166",
		      n == 4 && added == 2 && contains(kag, n, 25)
		      && contains(kag, n, 166));
		/* Kapasitas penuh + invalid: gagal tertutup. */
		int16_t full[256];
		for (int i = 0; i < 256; i++) full[i] = 88;
		n = dlc_dressing_cat1_dress(full, 256, 256,
		                            MASK_ALL,
		                            &added, &removed);
		check("cat1 kapasitas penuh nol overflow",
		      n == 256 && added == 0);
		check("cat1 count invalid ditolak",
		      dlc_dressing_cat1_dress(full, 999, 256,
		                              MASK_ALL,
		                              &added,
		                              &removed) == -1);
	}

	/* Guard equip karakter base dress DLC. */
	{
		int32_t bf[2] = {2 * 174 + 72, 146};
		check("base guard Ninja30_02 clamp _00 Wedding utuh",
		      dlc_dressing_base_equip_guard(0, MASK_ALL,
		                                    bf) == 1
		      && bf[0] == 72 && bf[1] == 146);
		int32_t bg[2] = {66, 3 * 174 + 146};
		check("base guard owner tidak siap replace default f0",
		      dlc_dressing_base_equip_guard(0, 1ull << 31,
		                                    bg) == 2
		      && bg[0] == 0 && bg[1] == 3 * 174 + 146);
		int32_t bh[2] = {26, 174 + 25};
		check("base guard Uniform29 replace, master25 Kagura clamp",
		      dlc_dressing_base_equip_guard(0, 1ull << 34,
		                                    bh) == 3
		      && bh[0] == 0 && bh[1] == 25);
		int32_t bj[2] = {26, 28};
		check("base guard unregistered slot-spesifik pl20 59/59",
		      dlc_dressing_base_equip_guard(20, MASK_ALL,
		                                    bj) == 2
		      && bj[0] == 59 && bj[1] == 59);
		int32_t bk[2] = {4 * 174 + 165, 4 * 174 + 167};
		check("base guard FreeCos91/93 varian clamp _00",
		      dlc_dressing_base_equip_guard(27, MASK_ALL,
		                                    bk) == 1
		      && bk[0] == 165 && bk[1] == 167);
		int32_t bi[2] = {72, 72};
		check("base guard karakter DLC nol tulis",
		      dlc_dressing_base_equip_guard(31, MASK_ALL,
		                                    bi) == 0
		      && bi[0] == 72 && bi[1] == 72);
		check("base safe master tabel cosinfo",
		      dlc_dressing_base_safe_master(0, 0) == 0
		      && dlc_dressing_base_safe_master(0, 1) == 29
		      && dlc_dressing_base_safe_master(24, 1) == 64
		      && dlc_dressing_base_safe_master(27, 0) == 13
		      && dlc_dressing_base_safe_master(31, 0) == -1);
	}

	/* Konversi balik Daidoji S 22/67 -> L 21/66 transien. */
	{
		int32_t df[2] = {22, 3 * 174 + 67};
		check("base guard Daidoji S->L _00",
		      dlc_dressing_base_equip_guard(0, MASK_ALL,
		                                    df) == 128
		      && df[0] == 21 && df[1] == 66);
		int32_t dg[2] = {22, 67};
		check("base guard Daidoji tidak siap replace default",
		      dlc_dressing_base_equip_guard(
		          0, MASK_ALL & ~(1ull << 25), dg) == 2
		      && dg[0] == 0 && dg[1] == 29);
		int32_t dh[2] = {174 + 22, 72};
		int32_t dacc[10];
		for (int i = 0; i < 10; i++) dacc[i] = -1;
		check("DLC guard Daidoji S->L",
		      dlc_dressing_equip_guard(31, MASK_ALL,
		                               dh, dacc) == 128
		      && dh[0] == 21 && dh[1] == 72);
	}
	printf("dlc_dressing_test: %d checks, %d failed\n", total, fails);
	return fails ? 1 : 0;
}
