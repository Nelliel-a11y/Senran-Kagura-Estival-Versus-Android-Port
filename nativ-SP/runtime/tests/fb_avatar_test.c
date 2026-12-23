/* Avatar Free Battle (runtime/ui/fb_avatar.h): CAT/GXT sintetis
 * chr_icon (nama dui_tex_mini_plNN + sisipan pl05a/pl11a seperti asli,
 * BC3 128x128 Morton) + prioritas sumber mod/base. Warna tiap tekstur
 * unik per id, jadi pemetaan nama->sel terbukti, bukan indeks GXT.
 * Build: cc -O1 -g -Wall -Wextra -I ../ui fb_avatar_test.c */
#include "freebattle.h"
#include "fb_avatar.h"
#include <assert.h>

/* definisi kuat flag siap (di APK dari repatch.h weak-shared):
 * test mengendalikan roster Ayame28/Ryofu31 + supplement pl31. */
int repatch_dlc_ayame_ready_shared;
int repatch_dlc_ryofu_ready_shared;
int repatch_dlc_sonsaku_ready_shared;
int repatch_dlc_ayane29_ready_shared;
int repatch_dlc_rin_ready_shared;
int repatch_dlc_daidoji_ready_shared;
int repatch_dlc_kanu_ready_shared;
int repatch_dlc_naraku_ready_shared;
int repatch_dlc_kagura_ready_shared;
static void set_ready_next(int daidoji, int kanu, int naraku,
                           int kagura) {
	__atomic_store_n(&repatch_dlc_daidoji_ready_shared, daidoji,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_kanu_ready_shared, kanu,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_naraku_ready_shared, naraku,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_kagura_ready_shared, kagura,
	                 __ATOMIC_RELEASE);
}
static void set_ready(int ayame, int ryofu, int sonsaku,
                      int ayane, int rin) {
	__atomic_store_n(&repatch_dlc_ayame_ready_shared, ayame,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_ryofu_ready_shared, ryofu,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_sonsaku_ready_shared, sonsaku,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_ayane29_ready_shared, ayane,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_rin_ready_shared, rin,
	                 __ATOMIC_RELEASE);
}

static char T[512];
static int fails;
static void check(const char *what, int ok) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) fails++;
}
static void wr32(uint8_t *p, uint32_t v) {
	p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}
static void wr64(uint8_t *p, uint64_t v) { wr32(p, (uint32_t)v); wr32(p + 4, (uint32_t)(v >> 32)); }
static void putn(const char *rel, const void *data, size_t len) {
	char p[1024]; snprintf(p, sizeof p, "%s/%s", T, rel);
	for (char *q = p + strlen(T) + 1; *q; q++)
		if (*q == '/') { *q = 0; mkdir(p, 0755); *q = '/'; }
	FILE *f = fopen(p, "wb"); assert(f);
	assert(fwrite(data, 1, len, f) == len); fclose(f);
}
/* Morton independen: bit y genap, bit x ganjil (gxt_bc.py) */
static int morton(int x, int y) {
	int idx = 0;
	for (int b = 0; b < 5; b++) {
		idx |= ((y >> b) & 1) << (2 * b);
		idx |= ((x >> b) & 1) << (2 * b + 1);
	}
	return idx;
}
static uint16_t rgb565(int r, int g, int b) {
	return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}
/* tekstur BC3 128x128: semua blok warna (r,g,b) alpha 255, kecuali
 * gradient=1: blok (bx,by) warna (bx*8, by*8, 128) untuk bukti Morton */
static void make_tex(uint8_t *out, int r, int g, int b, int gradient) {
	for (int by = 0; by < 32; by++) for (int bx = 0; bx < 32; bx++) {
		uint8_t *blk = out + (size_t)morton(bx, by) * 16;
		memset(blk, 0, 16);
		blk[0] = blk[1] = gradient < 0 ? 0 : 255; /* alpha palet, indeks 0 */
		const uint16_t c = gradient > 0 ? rgb565(bx * 8, by * 8, 128)
		                            : rgb565(r, g, b);
		blk[8] = c; blk[9] = c >> 8; blk[10] = c; blk[11] = c >> 8;
	}
}
/* chr_icon.cat sintetis: root typed -> plain type2 -> typed -> plain
 * [nama, GXT]; urutan nama pl00..pl<max_id> dengan pl05a sesudah pl05
 * dan pl11a sesudah pl11 (seperti asli: pl28 indeks GXT 30, pl31
 * indeks 33), warna tekstur plNN = (base_r+NN*10, 40, 200),
 * pl05a/pl11a hijau mencolok (tidak boleh masuk sel mana pun).
 * transparent_mask bit id: tekstur id itu alpha nol semua
 * (placeholder pl30/pl31 base/mod asli). base_r menggeser
 * merah (bedakan sumber). */
#define TEX_MAX 40
static size_t make_chr_icon_ex(uint8_t *out, int base_r, int max_id,
                               uint64_t transparent_mask) {
	char names[1024]; size_t nl = 0;
	int ids[TEX_MAX], n = 0;
	for (int i = 0; i <= max_id; i++) {
		nl += (size_t)snprintf(names + nl, sizeof names - nl,
		                       "dui_tex_mini_pl%02d,\r\n", i);
		ids[n++] = i;
		if (i == 5 || i == 11) {
			nl += (size_t)snprintf(names + nl, sizeof names - nl,
			                       "dui_tex_mini_pl%02da,\r\n", i);
			ids[n++] = 90 + i;
		}
	}
	const int tex_n = n;
	assert(tex_n <= TEX_MAX);
	const size_t gxt_len = 32 + (size_t)tex_n * 32 + (size_t)tex_n * 16384;
	uint8_t *gxt = calloc(1, gxt_len);
	memcpy(gxt, "GXT\0", 4);
	wr32(gxt + 4, 0x10000003); wr32(gxt + 8, (uint32_t)tex_n);
	wr32(gxt + 12, 32 + (uint32_t)tex_n * 32);
	wr32(gxt + 16, (uint32_t)tex_n * 16384);
	for (int i = 0; i < tex_n; i++) {
		uint8_t *rec = gxt + 32 + (size_t)i * 32;
		wr32(rec, 32 + (uint32_t)tex_n * 32 + (uint32_t)i * 16384);
		wr32(rec + 4, 16384);
		wr32(rec + 8, 0xffffffffu);
		wr32(rec + 20, 0x87000000u);        /* BC3 */
		rec[24] = 128; rec[26] = 128;       /* w/h u16 */
		rec[28] = 1;                        /* mip */
		uint8_t *tex = gxt + 32 + (size_t)tex_n * 32 + (size_t)i * 16384;
		if (ids[i] >= 90) make_tex(tex, 0, 255, 0, 0);
		else if (ids[i] < 35 && (transparent_mask & (1ull << ids[i])))
			make_tex(tex, 0, 0, 0, -1);   /* placeholder transparan */
		else if (ids[i] == 10) make_tex(tex, 0, 0, 0, 1);  /* Yumi gradient */
		else make_tex(tex, (base_r + ids[i] * 10) & 255, 40, 200, 0);
	}
	/* CAT: header 64 tiap node, anak sejajar 64 */
	const size_t names_off = 64 * 4;
	const size_t gxt_off = names_off + ((nl + 63) & ~(size_t)63);
	const size_t total = gxt_off + ((gxt_len + 63) & ~(size_t)63);
	memset(out, 0, total);
	/* root typed 1 anak @64 (plain type2), anaknya typed @128, plain @192 */
	wr32(out, 1); wr32(out + 4, 1); wr32(out + 8, 0);
	wr32(out + 12, 64); wr32(out + 16, (uint32_t)(total - 64));
	wr32(out + 20, 2); wr32(out + 24, 1);
	uint8_t *n1 = out + 64;
	wr32(n1, 0); wr32(n1 + 4, 1); wr32(n1 + 8, 2);
	wr32(n1 + 12, 64); wr32(n1 + 20, 64); wr32(n1 + 24, (uint32_t)(total - 128));
	uint8_t *n2 = out + 128;
	wr32(n2, 1); wr32(n2 + 4, 1); wr32(n2 + 8, 0);
	wr32(n2 + 12, 64); wr32(n2 + 16, (uint32_t)(total - 192));
	wr32(n2 + 20, 0); wr32(n2 + 24, 2);
	uint8_t *n3 = out + 192;
	wr32(n3, 0); wr32(n3 + 4, 2); wr32(n3 + 8, 0);
	wr32(n3 + 12, 64);
	wr32(n3 + 20, (uint32_t)(names_off - 192));
	wr32(n3 + 24, (uint32_t)(gxt_off - 192));
	wr32(n3 + 28, (uint32_t)nl);
	wr32(n3 + 32, (uint32_t)gxt_len);
	memcpy(out + names_off, names, nl);
	memcpy(out + gxt_off, gxt, gxt_len);
	free(gxt);
	return total;
}
static size_t make_chr_icon(uint8_t *out, int base_r) {
	return make_chr_icon_ex(out, base_r, 27, 0);
}
static const uint8_t *cell_px(const FbAvatarAtlas *at, int id, int x, int y) {
	return at->rgba + ((size_t)((id / 5) * 128 + y) * FB_AV_W
	                   + (id % 5) * 128 + x) * 4;
}

int main(void) {
	char tmpl[] = "/tmp/fb-avatar-test-XXXXXX";
	assert(mkdtemp(tmpl)); snprintf(T, sizeof T, "%s", tmpl);
	char fs[600]; snprintf(fs, sizeof fs, "%s/fs", T);
	static uint8_t cat[700000];
	const size_t cat_len = make_chr_icon(cat, 0);

	/* parse langsung: 25/25, pemetaan nama (pl06 sesudah pl05a) */
	FbAvatarAtlas at; memset(&at, 0, sizeof at);
	at.rgba = calloc((size_t)FB_AV_W * FB_AV_H, 4);
	check("parse chr_icon sintetis", fb_av_parse_cat(cat, cat_len, &at) == 0);
	check("26 roster terisi (0..24+Sayuri27, Rin26 belum siap ditahan)",
	      at.loaded_mask == (0x1ffffffu | (1u << 27)));
	const uint8_t *yomi = cell_px(&at, 6, 64, 64);   /* pl06 merah 60 */
	check("Yomi (pl06, sesudah pl05a) warna id-nya, bukan hijau pl05a",
	      yomi[0] > 50 && yomi[0] < 70 && yomi[1] < 60 && yomi[3] == 255);
	const uint8_t *miyabi = cell_px(&at, 15, 64, 64);
	check("Miyabi (pl15) merah 150", miyabi[0] > 140 && miyabi[0] < 165);
	/* Morton: gradient Yumi blok (bx,by) -> piksel (bx*4,by*4) */
	const uint8_t *g1 = cell_px(&at, 10, 4 * 20, 4 * 3);
	const uint8_t *g2 = cell_px(&at, 10, 4 * 3, 4 * 20);
	check("deswizzle Morton tidak tertukar x/y",
	      g1[0] > 150 && g1[1] < 40 && g2[0] < 40 && g2[1] > 150);
	check("bbox alpha penuh untuk tekstur opak",
	      at.box[6][0] == 0 && at.box[6][2] == 1);
	free(at.rgba);

	/* rusak: ditolak bersih, tidak crash */
	memset(&at, 0, sizeof at);
	at.rgba = calloc((size_t)FB_AV_W * FB_AV_H, 4);
	check("CAT sampah ditolak", fb_av_parse_cat((const uint8_t *)"xxxx", 4, &at) != 0);
	static uint8_t bad[700000];
	memcpy(bad, cat, cat_len);
	memset(bad + 300, 0xff, 64);   /* rusak header GXT/leaf */
	check("CAT rusak ditolak atau parsial aman",
	      fb_av_parse_cat(bad, cat_len, &at) != 0 || at.loaded_mask != (0x1ffffffu | (1u << 27)));
	free(at.rgba);

	/* sumber: base Chunk saja */
	{
		uint8_t fn[256] = {0};
		wr32(fn + 4, 1); wr32(fn + 8, 16);
		wr32(fn + 12, 0);   /* entry0 chunk0 */
		memcpy(fn + 16, "Ui/chr_icon.cat", 16);
		putn("fs/app0/Fnames/filename.bin", fn, 32);
		uint8_t bin[32] = {0}; wr64(bin + 8, 1);
		wr64(bin + 16, cat_len); wr64(bin + 24, 0);
		putn("fs/app0/tpk/Chunk00.bin", bin, sizeof bin);
		putn("fs/app0/tpk/Chunk00.tpk", cat, cat_len);
	}
	check("load base Chunk", fb_avatar_load(fs, &at) == 0
	      && !strcmp(at.source, "base Chunk") && at.loaded_mask == (0x1ffffffu | (1u << 27)));
	free(at.rgba);
	check("source_key base = 0", fb_avatar_source_key(fs) == 0);

	/* mod ON menang atas base; urutan nama pertama menang */
	static uint8_t cat_mod[700000];
	const size_t mod_len = make_chr_icon(cat_mod, 100);
	putn("fs/repatch/020-mod-b/Ui/chr_icon.cat", cat_mod, mod_len);
	check("load mod 020 menang atas base", fb_avatar_load(fs, &at) == 0
	      && !strcmp(at.source, "mod 020-mod-b"));
	const uint8_t *asuka = cell_px(&at, 0, 64, 64);
	check("warna mod (merah +100)", asuka[0] > 90 && asuka[0] < 115);
	free(at.rgba);
	const unsigned key1 = fb_avatar_source_key(fs);
	check("source_key mod != 0", key1 != 0);

	/* 00-update diabaikan (Ui/ base-coherent v169) */
	putn("fs/repatch/00-update/Ui/chr_icon.cat", cat, cat_len);
	check("00-update tidak mengubah sumber/key",
	      fb_avatar_source_key(fs) == key1);

	/* mod lebih prioritas tapi rusak -> jatuh ke mod berikutnya */
	putn("fs/repatch/010-mod-rusak/Ui/chr_icon.cat", "bukan cat", 9);
	check("mod rusak dilewati ke 020", fb_avatar_load(fs, &at) == 0
	      && !strcmp(at.source, "mod 020-mod-b"));
	free(at.rgba);

	/* mod OFF dilewati; semua mod off -> base lagi */
	putn("fs/repatch/020-mod-b.off", "", 0);
	putn("fs/repatch/010-mod-rusak.off", "", 0);
	check("mod OFF -> base Chunk", fb_avatar_load(fs, &at) == 0
	      && !strcmp(at.source, "base Chunk"));
	free(at.rgba);
	check("source_key kembali 0", fb_avatar_source_key(fs) == 0);

	/* ---- Ayame/Rin/Ayane asli di base, Sonsaku pl30/Ryofu pl31
	 * placeholder base, ikon asli hanya patch (vc206):
	 * supplement sel pl30+pl31 saja ---- */
	{
		static uint8_t primary[700000], patch[700000];
		const size_t prim_len = make_chr_icon_ex(primary, 0, 34, (1ull << 30) | (1ull << 31) | (1ull << 32));
		const size_t patch_len = make_chr_icon_ex(patch, 100, 34, 0);
		/* base Chunk00 = primary (pl31 transparan, pl28 asli) */
		uint8_t bin[32] = {0}; wr64(bin + 8, 1);
		wr64(bin + 16, prim_len); wr64(bin + 24, 0);
		putn("fs/app0/tpk/Chunk00.bin", bin, sizeof bin);
		putn("fs/app0/tpk/Chunk00.tpk", primary, prim_len);
		/* patch 00-update: Ui/chr_icon.cat = Chunk33 idx3 (seperti
		 * data asli Nelliel), bukan file longgar Ui/ */
		uint8_t fn[256] = {0};
		wr32(fn + 4, 1); wr32(fn + 8, 16);
		wr32(fn + 12, (3u << 16) | (33u << 8));
		memcpy(fn + 16, "Ui/chr_icon.cat", 16);
		putn("fs/repatch/00-update/Fnames/filename.bin", fn, 32);
		uint8_t pbin[16 + 4 * 16] = {0}; wr64(pbin + 8, 4);
		wr64(pbin + 16 + 3 * 16, patch_len); wr64(pbin + 16 + 3 * 16 + 8, 0);
		putn("fs/repatch/00-update/tpk/Chunk33.bin", pbin, sizeof pbin);
		putn("fs/repatch/00-update/tpk/Chunk33.tpk", patch, patch_len);

		set_ready(1, 1, 1, 1, 1);
		memset(&at, 0, sizeof at);
		at.rgba = calloc((size_t)FB_AV_W * FB_AV_H, 4);
		check("parse primary pl00-34: Rin26/Ayame28/Ayane29 terisi, Sonsaku30/Ryofu31 placeholder tidak, 25/32-34 ditahan",
		      fb_av_parse_cat(primary, prim_len, &at) == 0
		      && at.loaded_mask == (0x1ffffffu | (1u << 26) | (1u << 27)
		                            | (1u << 28) | (1u << 29)));
		const uint8_t *ayame = cell_px(&at, 28, 64, 64);
		check("Ayame dari primary (merah 24), indeks GXT 30 bukan id",
		      ayame[0] > 16 && ayame[0] < 34 && ayame[3] == 255);
		free(at.rgba);

		check("load siap: base + supplement patch pl30/pl31 saja",
		      fb_avatar_load(fs, &at) == 0
		      && !strcmp(at.source, "base Chunk +patch pl30/pl31")
		      && at.loaded_mask == (0x1ffffffu | (1u << 26) | (1u << 27)
		                            | (1u << 28) | (1u << 29)
		                            | (1u << 30) | (1u << 31)));
		const uint8_t *ryofu = cell_px(&at, 31, 64, 64);
		const uint8_t *ayame2 = cell_px(&at, 28, 64, 64);
		const uint8_t *asuka2 = cell_px(&at, 0, 64, 64);
		check("Ryofu ikon patch (merah 154, alpha penuh, bbox penuh)",
		      ryofu[0] > 144 && ryofu[0] < 165 && ryofu[3] == 255
		      && fb_av_cell_alpha_px(&at, 31) == 128 * 128
		      && at.box[31][0] == 0 && at.box[31][2] == 1);
		check("Ayame+Asuka tetap primary, tidak ditimpa patch",
		      ayame2[0] > 16 && ayame2[0] < 34 && asuka2[0] < 10);
		const uint8_t *sonsaku = cell_px(&at, 30, 64, 64);
		const uint8_t *rin = cell_px(&at, 26, 64, 64);
		const uint8_t *ayane = cell_px(&at, 29, 64, 64);
		check("Sonsaku ikon patch (merah 144), Rin/Ayane primary (4/34)",
		      sonsaku[0] > 134 && sonsaku[0] < 155 && sonsaku[3] == 255
		      && fb_av_cell_alpha_px(&at, 30) == 128 * 128
		      && rin[0] < 14 && ayane[0] > 26 && ayane[0] < 44);
		free(at.rgba);
		/* hanya Sonsaku siap: supplement pl30 saja */
		set_ready(0, 0, 1, 0, 0);
		check("hanya Sonsaku siap: base +patch pl30, bit lain kosong",
		      fb_avatar_load(fs, &at) == 0
		      && !strcmp(at.source, "base Chunk +patch pl30")
		      && at.loaded_mask == (0x1ffffffu | (1u << 27) | (1u << 30))
		      && fb_avatar_source_key(fs) != 0);
		free(at.rgba);
		/* hanya Rin+Ayane siap: ikon primary, patch tidak dibaca */
		set_ready(0, 0, 0, 1, 1);
		check("hanya Rin+Ayane siap: base persis tanpa supplement",
		      fb_avatar_load(fs, &at) == 0
		      && !strcmp(at.source, "base Chunk")
		      && at.loaded_mask == (0x1ffffffu | (1u << 26) | (1u << 27)
		                            | (1u << 29))
		      && fb_avatar_source_key(fs) != 0);
		free(at.rgba);
		/* semua siap: supplement pl30/pl31/pl32, Daidoji/
		 * Naraku/Kagura primary asli, mask u64 bit25/32-34 */
		set_ready(1, 1, 1, 1, 1);
		set_ready_next(1, 1, 1, 1);
		check("semua siap: base +patch pl30/pl31/pl32, mask 25/32/33/34",
		      fb_avatar_load(fs, &at) == 0
		      && !strcmp(at.source, "base Chunk +patch pl30/pl31/pl32")
		      && at.loaded_mask == (0x1ffffffull | (1ull << 25)
		                            | (1ull << 26) | (1ull << 27)
		                            | (1ull << 28) | (1ull << 29)
		                            | (1ull << 30) | (1ull << 31)
		                            | (1ull << 32) | (1ull << 33)
		                            | (1ull << 34)));
		const uint8_t *kanu = cell_px(&at, 32, 64, 64);
		const uint8_t *daidoji = cell_px(&at, 25, 64, 64);
		const uint8_t *naraku = cell_px(&at, 33, 64, 64);
		const uint8_t *kagura = cell_px(&at, 34, 64, 64);
		check("Kan'u ikon patch, Daidoji/Naraku/Kagura primary",
		      kanu[0] > 154 && kanu[0] < 175 && kanu[3] == 255
		      && daidoji[0] > 240 && naraku[0] > 64 && naraku[0] < 85
		      && kagura[0] > 74 && kagura[0] < 95);
		free(at.rgba);
		/* hanya Kan'u siap: supplement pl32 saja */
		set_ready(0, 0, 0, 0, 0);
		set_ready_next(0, 1, 0, 0);
		check("hanya Kan'u siap: base +patch pl32",
		      fb_avatar_load(fs, &at) == 0
		      && !strcmp(at.source, "base Chunk +patch pl32")
		      && at.loaded_mask == (0x1ffffffull | (1ull << 27)
		                            | (1ull << 32))
		      && fb_avatar_source_key(fs) != 0);
		free(at.rgba);
		/* hanya Daidoji/Naraku/Kagura: primary, tanpa supplement */
		set_ready_next(1, 0, 1, 1);
		check("hanya Daidoji/Naraku/Kagura siap: base tanpa supplement",
		      fb_avatar_load(fs, &at) == 0
		      && !strcmp(at.source, "base Chunk")
		      && at.loaded_mask == (0x1ffffffull | (1ull << 25)
		                            | (1ull << 27) | (1ull << 33)
		                            | (1ull << 34))
		      && fb_avatar_source_key(fs) != 0);
		free(at.rgba);
		set_ready_next(0, 0, 0, 0);
		set_ready(1, 1, 1, 1, 1);
		check("source_key siap != 0 (reload saat registrasi berubah)",
		      fb_avatar_source_key(fs) != 0);

		/* OFF: patch ada tapi tidak dibaca, roster/avatar lama persis */
		set_ready(0, 0, 0, 0, 0);
		check("OFF: base persis 26 ikon, tanpa karakter DLC/patch",
		      fb_avatar_load(fs, &at) == 0
		      && !strcmp(at.source, "base Chunk")
		      && at.loaded_mask == (0x1ffffffu | (1u << 27)));
		free(at.rgba);
		check("source_key OFF kembali 0", fb_avatar_source_key(fs) == 0);

		/* siap tapi patch absen: Ryofu inisial, Ayame tetap tampil */
		set_ready(1, 1, 1, 1, 1);
		char pp[1024];
		snprintf(pp, sizeof pp,
		         "%s/fs/repatch/00-update/tpk/Chunk33.tpk", T);
		remove(pp);
		check("patch absen: Rin/Ayame/Ayane tampil, Sonsaku/Ryofu bit kosong (inisial)",
		      fb_avatar_load(fs, &at) == 0
		      && !strcmp(at.source, "base Chunk")
		      && (at.loaded_mask & (1u << 26))
		      && (at.loaded_mask & (1u << 28))
		      && (at.loaded_mask & (1u << 29))
		      && !(at.loaded_mask & (1u << 30))
		      && !(at.loaded_mask & (1u << 31)));
		free(at.rgba);
		putn("fs/repatch/00-update/tpk/Chunk33.tpk", patch, patch_len);

		/* mod pemenang berikon pl31 asli: patch tidak menimpa */
		static uint8_t modcat[700000];
		const size_t modcat_len = make_chr_icon_ex(modcat, 50, 34, 0);
		set_ready_next(0, 1, 0, 0);
		putn("fs/repatch/020-mod-b/Ui/chr_icon.cat", modcat, modcat_len);
		snprintf(pp, sizeof pp, "%s/fs/repatch/020-mod-b.off", T);
		remove(pp);
		check("mod pl30/pl31/pl32 asli menang, tanpa supplement patch",
		      fb_avatar_load(fs, &at) == 0
		      && !strcmp(at.source, "mod 020-mod-b")
		      && (at.loaded_mask & (1ull << 31))
		      && (at.loaded_mask & (1ull << 32)));
		const uint8_t *ryofu_mod = cell_px(&at, 31, 64, 64);
		const uint8_t *sonsaku_mod = cell_px(&at, 30, 64, 64);
		check("Ryofu/Sonsaku warna mod (merah 104/94), bukan patch",
		      ryofu_mod[0] > 94 && ryofu_mod[0] < 115 &&
		      sonsaku_mod[0] > 84 && sonsaku_mod[0] < 105);
		free(at.rgba);
		putn("fs/repatch/020-mod-b.off", "", 0);
		set_ready_next(0, 0, 0, 0);
		set_ready(0, 0, 0, 0, 0);
	}

	/* tidak ada sumber sama sekali -> gagal bersih, rgba NULL */
	char fs2[600]; snprintf(fs2, sizeof fs2, "%s/kosong", T);
	check("tanpa data impor: gagal + rgba NULL (UI inisial)",
	      fb_avatar_load(fs2, &at) != 0 && at.rgba == NULL);

	printf("%s (%d gagal)\n", fails ? "FAILED" : "all passed", fails);
	return fails != 0;
}
