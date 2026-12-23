/* Senran Free Battle avatar karakter (panel Nirkabel / Game > FREE BATTLE):
 * ikon wajah chibi yang sama dengan daftar Karakter Ruang Ganti, dibaca
 * SAAT RUNTIME dari data impor pengguna sendiri -- tidak ada aset game
 * yang dibundel ke APK. Sumbernya Ui/chr_icon.cat (log 2026-12-20
 * 09:36: diserve dari mod Miyabi; entri base Chunk00+115586624,
 * 624896 byte): CAT berisi leaf nama dui_tex_mini_plNN + leaf GXT
 * 38 tekstur BC3 128x128 Morton-swizzled (pl00..pl34 + pl05a/pl11a/
 * pl99, jadi indeks GXT BUKAN id karakter -- pemetaan wajib lewat nama).
 * Prioritas sumber sama dengan yang diserve game (repatch.h): mod
 * pengguna ON urutan nama (folder pertama menang, .off dilewati),
 * lalu entri base lewat fb_extract_internal. 00-update SENGAJA
 * dilewati untuk sumber utama: sejak v169 Ui/ patch tidak dioverlay
 * (base-coherent), jadi avatar patch tidak boleh tampil beda dari
 * game. SATU pengecualian sempit (log/screenshot HP vc206
 * 2026-12-21): chr_icon base DAN mod Miyabi memuat nama
 * dui_tex_mini_pl31 (indeks GXT 33) tetapi teksturnya placeholder
 * nyaris transparan yang identik untuk pl30/pl31/pl32 (alpha>=24
 * hanya 1 px), sedangkan Ayame pl28 (indeks GXT 30) ikon aslinya
 * sudah ada di base -- itu sebabnya Ayame tampil begitu roster
 * pl28 dibuka, Ryofu hanya teks. Ikon Ryofu asli hanya ada di
 * chr_icon patch (Chunk33 idx3, tekstur pl30/pl31/pl32 satu-
 * satunya beda dari base; pl28 patch identik base). Jadi HANYA
 * sel pl30 (Sonsaku)/pl31 (Ryofu)/pl32 (Kan'u) yang kosong/
 * placeholder, dan HANYA bila karakter itu siap (registrasi
 * DLC atomik, toggle ON), dilengkapi dari entri
 * Ui/chr_icon.cat 00-update pengguna sendiri; sel lain (termasuk
 * Daidoji/Rin/Ayame/Ayane/Naraku/Kagura yang ikonnya asli di
 * base dan pl30/pl31/pl32 asli dari mod pemenang) tidak
 * pernah ditimpa.
 * OFF/tidak siap = 00-update tidak dibaca sama sekali. Sel
 * placeholder (alpha nyaris nol) tidak dihitung ikon: fallback
 * inisial, bukan sliver tak terlihat. Mod yang
 * chr_icon.cat-nya rusak/format lain dilewati ke sumber berikutnya;
 * semua gagal = atlas kosong, UI menggambar inisial (tidak crash,
 * tidak menggeser panel). Dekode BC1/BC3 + deswizzle Morton port dari
 * mod-tools/gxt_bc.py (terbukti 2026-12-17, deswizzle->reswizzle
 * byte-identik). Header-only C, diuji runtime/tests/fb_avatar_test.c.
 * Wajib include freebattle.h dulu (fb_extract_internal/fb_read_whole). */
#ifndef FB_AVATAR_H
#define FB_AVATAR_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>

#define FB_AV_CELL 128                 /* ikon chr_icon 128x128 */
#define FB_AV_COLS 5
#define FB_AV_ROWS 7                   /* id 0..34 (Daidoji25/Rin26 baris5, Sonsaku30/Ryofu31/Kan'u32/Naraku33/Kagura34 baris6) */
#define FB_AV_W (FB_AV_COLS * FB_AV_CELL)
#define FB_AV_H (FB_AV_ROWS * FB_AV_CELL)
/* ikon asli alpha>=24 ribuan px (terkecil roster 3169); placeholder
 * pl30/31/32 base = 1 px. Di bawah ini = bukan ikon. */
#define FB_AV_MIN_ALPHA_PX 64

typedef struct {
	uint8_t *rgba;                     /* FB_AV_W x FB_AV_H, NULL = gagal */
	uint64_t loaded_mask;              /* bit id karakter yang terisi (id32-34: u64) */
	float box[FB_CHAR_N][4];           /* bbox alpha dlm sel: x0 y0 x1 y1 (0..1) */
	char source[160];                  /* "mod <nama>" / "base Chunk" / "-" */
} FbAvatarAtlas;

/* ---- BC1/BC3 + Morton (port gxt_bc.py) ---- */
static int fb_av_bits(int n) { int b = 0; while ((1 << b) < n) b++; return b; }
static int fb_av_morton(int x, int y, int bw, int bh) {
	int idx = 0;
	const int bx = fb_av_bits(bw), by = fb_av_bits(bh);
	const int common = bx < by ? bx : by;
	for (int bit = 0; bit < common; bit++) {
		idx |= ((y >> bit) & 1) << (2 * bit);
		idx |= ((x >> bit) & 1) << (2 * bit + 1);
	}
	if (by > common) idx |= (y >> common) << (2 * common);
	if (bx > common) idx |= (x >> common) << (2 * common);
	return idx;
}
static void fb_av_rgb565(uint16_t c, uint8_t rgb[3]) {
	const int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
	rgb[0] = (uint8_t)((r << 3) | (r >> 2));
	rgb[1] = (uint8_t)((g << 2) | (g >> 4));
	rgb[2] = (uint8_t)((b << 3) | (b >> 2));
}
/* satu blok BC1 (8 byte) -> 16 piksel RGBA; alpha_from_bc3 != 0 berarti
 * palet warna selalu 4 warna (mode BC3), alpha diisi pemanggil. */
static void fb_av_bc1_block(const uint8_t *blk, int bc3, uint8_t px[16][4]) {
	const uint16_t c0 = (uint16_t)(blk[0] | blk[1] << 8);
	const uint16_t c1 = (uint16_t)(blk[2] | blk[3] << 8);
	uint8_t pal[4][4];
	fb_av_rgb565(c0, pal[0]); pal[0][3] = 255;
	fb_av_rgb565(c1, pal[1]); pal[1][3] = 255;
	if (c0 > c1 || bc3) {
		for (int ch = 0; ch < 3; ch++) {
			pal[2][ch] = (uint8_t)((2 * pal[0][ch] + pal[1][ch] + 1) / 3);
			pal[3][ch] = (uint8_t)((pal[0][ch] + 2 * pal[1][ch] + 1) / 3);
		}
		pal[2][3] = pal[3][3] = 255;
	} else {
		for (int ch = 0; ch < 3; ch++)
			pal[2][ch] = (uint8_t)((pal[0][ch] + pal[1][ch] + 1) / 2);
		pal[2][3] = 255;
		pal[3][0] = pal[3][1] = pal[3][2] = pal[3][3] = 0;
	}
	const uint32_t bits = fb_rd32(blk, 4);
	for (int i = 0; i < 16; i++) memcpy(px[i], pal[(bits >> (2 * i)) & 3], 4);
}
static void fb_av_bc3_alpha(const uint8_t *blk, uint8_t px[16][4]) {
	const int a0 = blk[0], a1 = blk[1];
	int pal[8];
	pal[0] = a0; pal[1] = a1;
	if (a0 > a1) {
		for (int i = 1; i < 7; i++) pal[1 + i] = ((7 - i) * a0 + i * a1 + 3) / 7;
	} else {
		for (int i = 1; i < 5; i++) pal[1 + i] = ((5 - i) * a0 + i * a1 + 2) / 5;
		pal[6] = 0; pal[7] = 255;
	}
	uint64_t bits = 0;
	for (int i = 0; i < 6; i++) bits |= (uint64_t)blk[2 + i] << (8 * i);
	for (int i = 0; i < 16; i++) px[i][3] = (uint8_t)pal[(bits >> (3 * i)) & 7];
}
/* tekstur GXT swizzled -> sel atlas (RGBA, stride FB_AV_W*4) di (cx,cy);
 * ukuran sumber boleh bukan 128: nearest-sample ke sel 128. */
static int fb_av_decode_tex(const uint8_t *data, size_t size, int w, int h,
                            uint32_t fmt, uint8_t *atlas, int cx, int cy) {
	const int bc3 = fmt == 0x87000000u;
	if (!bc3 && fmt != 0x85000000u) return -1;
	if (w < 4 || h < 4 || w % 4 || h % 4 || w > 1024 || h > 1024) return -1;
	const int bw = w / 4, bh = h / 4, bb = bc3 ? 16 : 8;
	if (size < (size_t)bw * bh * bb) return -1;
	uint8_t *img = (uint8_t *)malloc((size_t)w * h * 4);
	if (!img) return -1;
	for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
		const uint8_t *blk = data + (size_t)fb_av_morton(bx, by, bw, bh) * bb;
		uint8_t px[16][4];
		if (bc3) { fb_av_bc1_block(blk + 8, 1, px); fb_av_bc3_alpha(blk, px); }
		else fb_av_bc1_block(blk, 0, px);
		for (int i = 0; i < 16; i++) {
			const int x = bx * 4 + i % 4, y = by * 4 + i / 4;
			memcpy(img + ((size_t)y * w + x) * 4, px[i], 4);
		}
	}
	for (int y = 0; y < FB_AV_CELL; y++) for (int x = 0; x < FB_AV_CELL; x++) {
		const int sx = x * w / FB_AV_CELL, sy = y * h / FB_AV_CELL;
		memcpy(atlas + ((size_t)(cy * FB_AV_CELL + y) * FB_AV_W
		                + cx * FB_AV_CELL + x) * 4,
		       img + ((size_t)sy * w + sx) * 4, 4);
	}
	free(img);
	return 0;
}

/* ---- CAT: cari leaf nama + leaf GXT (rekursif, semua batas dicek) ---- */
typedef struct { const uint8_t *names; size_t names_len;
                 const uint8_t *gxt; size_t gxt_len; } FbAvLeaves;
static int fb_av_cat_node(const uint8_t *d, size_t off, size_t size,
                          FbAvLeaves *out, int depth) {
	if (depth > 8 || size < 28 || off + size < off) return -1;
	const uint32_t flags = fb_rd32(d, off), count = fb_rd32(d, off + 4);
	const uint32_t type = fb_rd32(d, off + 8);
	if (flags > 1 || count < 1 || count > 512 || type > 16) return -1;
	const size_t table = flags ? off + 12 : off + 20;
	if (!flags && (fb_rd32(d, off + 12) != 64 || fb_rd32(d, off + 16) != 0))
		return -1;
	if (table + (size_t)count * 8 > off + size) return -1;
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t o = fb_rd32(d, table + 4 * i);
		const uint32_t s = fb_rd32(d, table + 4 * count + 4 * i);
		if (!o || o % 64 || !s || o >= size || s > size - o) return -1;
		const uint8_t *child = d + off + o;
		if (s >= 4 && !memcmp(child, "GXT\0", 4)) {
			out->gxt = child; out->gxt_len = s;
		} else if (s > 16 && s < 65536 && memchr(child, ',', s)
		           && !memcmp(child, "dui_tex_mini_", 13)) {
			out->names = child; out->names_len = s;
		} else if (fb_av_cat_node(d, off + o, s, out, depth + 1)) {
			/* leaf lain (tmd0/bin/dll) diabaikan, bukan error */
		}
	}
	return 0;
}
/* jumlah px alpha>=24 dalam sel id (placeholder base pl30/31/32 = 1) */
static int fb_av_cell_alpha_px(const FbAvatarAtlas *at, int id) {
	int n = 0;
	for (int y = 0; y < FB_AV_CELL; y++)
		for (int x = 0; x < FB_AV_CELL; x++)
			if (at->rgba[((size_t)((id / FB_AV_COLS) * FB_AV_CELL + y)
			              * FB_AV_W + (id % FB_AV_COLS) * FB_AV_CELL
			              + x) * 4 + 3] >= 24)
				n++;
	return n;
}
static void fb_av_clear_cell(FbAvatarAtlas *at, int id) {
	for (int y = 0; y < FB_AV_CELL; y++)
		memset(at->rgba + ((size_t)((id / FB_AV_COLS) * FB_AV_CELL + y)
		                   * FB_AV_W + (id % FB_AV_COLS) * FB_AV_CELL) * 4,
		       0, FB_AV_CELL * 4);
}
/* chr_icon.cat -> atlas; 0 = minimal 1 karakter terisi.
 * only_id < 0: semua id roster (fb_char_ok, termasuk karakter
 * DLC hanya bila siap). only_id >= 0: HANYA id itu (supplement
 * pl30/pl31/pl32 dari patch; pemanggil sudah menggerbangi
 * kesiapan, sel lain tidak disentuh). Sel placeholder alpha
 * nyaris nol tidak dihitung. */
static int fb_av_parse_cat_id(const uint8_t *d, size_t len,
                              FbAvatarAtlas *at, int only_id) {
	FbAvLeaves lv = {0};
	if (!d || len < 128 || fb_av_cat_node(d, 0, len, &lv, 0)) return -1;
	if (!lv.names || !lv.gxt || lv.gxt_len < 32) return -1;
	const uint32_t tex_count = fb_rd32(lv.gxt, 8);
	const uint32_t data_off = fb_rd32(lv.gxt, 12);
	if (tex_count < 1 || tex_count > 256
	    || 32ull + (uint64_t)tex_count * 32 > lv.gxt_len
	    || data_off >= lv.gxt_len) return -1;
	/* nama ke-i = tekstur GXT ke-i ("nama,\r\n" berurutan) */
	int filled = 0;
	size_t pos = 0;
	for (uint32_t i = 0; i < tex_count && pos < lv.names_len; i++) {
		size_t end = pos;
		while (end < lv.names_len && lv.names[end] != ','
		       && lv.names[end] != '\r' && lv.names[end] != '\n') end++;
		const size_t nl = end - pos;
		/* tepat dui_tex_mini_plNN (tanpa akhiran a: pl05a/pl11a bukan
		 * karakter panel); NN dipetakan lewat nama, bukan indeks GXT
		 * (pl28 = indeks 30, pl31 = indeks 33 di chr_icon asli) */
		int id = -1;
		if (nl == 17 && !memcmp(lv.names + pos, "dui_tex_mini_pl", 15)
		    && lv.names[pos + 15] >= '0' && lv.names[pos + 15] <= '9'
		    && lv.names[pos + 16] >= '0' && lv.names[pos + 16] <= '9')
			id = (lv.names[pos + 15] - '0') * 10 + (lv.names[pos + 16] - '0');
		while (end < lv.names_len && (lv.names[end] == ','
		       || lv.names[end] == '\r' || lv.names[end] == '\n')) end++;
		pos = end;
		if (only_id >= 0 ? id != only_id : !fb_char_ok(id))
			continue;
		if (at->loaded_mask & (1ull << id))
			continue;
		const uint8_t *rec = lv.gxt + 32 + (size_t)i * 32;
		const uint32_t toff = fb_rd32(rec, 0), tsize = fb_rd32(rec, 4);
		const uint32_t fmt = fb_rd32(rec, 20);
		const int w = rec[24] | rec[25] << 8, h = rec[26] | rec[27] << 8;
		if (toff >= lv.gxt_len || tsize > lv.gxt_len - toff) continue;
		if (fb_av_decode_tex(lv.gxt + toff, tsize, w, h, fmt, at->rgba,
		                     id % FB_AV_COLS, id / FB_AV_COLS)) continue;
		if (fb_av_cell_alpha_px(at, id) < FB_AV_MIN_ALPHA_PX) {
			/* placeholder (pl30/pl31/pl32 base/mod): bukan ikon,
			 * jangan tandai terisi -- supplement patch / inisial */
			fb_av_clear_cell(at, id);
			continue;
		}
		at->loaded_mask |= 1ull << id;
		filled++;
	}
	if (!filled) return -1;
	/* bbox alpha per sel: wajah memenuhi kotak avatar, bukan 128 penuh
	 * (ikon stok wajahnya di paruh bawah; ikon mod bisa penuh). */
	for (int id = 0; id < FB_CHAR_N; id++) {
		float *b = at->box[id];
		b[0] = b[1] = 0; b[2] = b[3] = 1;
		if (!(at->loaded_mask & (1ull << id))) continue;
		int x0 = FB_AV_CELL, y0 = FB_AV_CELL, x1 = -1, y1 = -1;
		for (int y = 0; y < FB_AV_CELL; y++)
			for (int x = 0; x < FB_AV_CELL; x++) {
				const uint8_t a = at->rgba[((size_t)((id / FB_AV_COLS)
					* FB_AV_CELL + y) * FB_AV_W
					+ (id % FB_AV_COLS) * FB_AV_CELL + x) * 4 + 3];
				if (a < 24) continue;
				if (x < x0) x0 = x;
				if (x > x1) x1 = x;
				if (y < y0) y0 = y;
				if (y > y1) y1 = y;
			}
		if (x1 < 0) continue;
		/* margin 2px supaya outline putih tidak terpotong */
		x0 = x0 > 2 ? x0 - 2 : 0; y0 = y0 > 2 ? y0 - 2 : 0;
		x1 = x1 + 3 < FB_AV_CELL ? x1 + 3 : FB_AV_CELL;
		y1 = y1 + 3 < FB_AV_CELL ? y1 + 3 : FB_AV_CELL;
		b[0] = x0 / (float)FB_AV_CELL; b[1] = y0 / (float)FB_AV_CELL;
		b[2] = x1 / (float)FB_AV_CELL; b[3] = y1 / (float)FB_AV_CELL;
	}
	return 0;
}
static int fb_av_parse_cat(const uint8_t *d, size_t len, FbAvatarAtlas *at) {
	return fb_av_parse_cat_id(d, len, at, -1);
}

/* ---- sumber runtime: mod ON urutan nama -> base Chunk ---- */
static int fb_av_cmp_str(const void *a, const void *b) {
	return strcmp((const char *)a, (const char *)b);
}
static int fb_av_try_bytes(const uint8_t *d, size_t len, const char *src,
                           FbAvatarAtlas *at) {
	memset(at->rgba, 0, (size_t)FB_AV_W * FB_AV_H * 4);
	at->loaded_mask = 0;
	if (fb_av_parse_cat(d, len, at)) return -1;
	snprintf(at->source, sizeof at->source, "%s", src);
	return 0;
}
/* kandidat mod: folder fs/repatch urutan nama yang punya
 * Ui/chr_icon.cat dan ON (pertama menang, sama seperti serve
 * repatch.h); 00-update dilewati (Ui/ patch base-coherent v169). */
static int fb_av_mod_candidates(const char *fs, char names[][72], int max) {
	char dir[1200];
	snprintf(dir, sizeof dir, "%s/repatch", fs);
	DIR *dp = opendir(dir);
	if (!dp) return 0;
	int n = 0;
	struct dirent *de;
	while ((de = readdir(dp)) && n < max) {
		const char *nm = de->d_name;
		const size_t l = strlen(nm);
		if (nm[0] == '.' || l >= 72) continue;
		if (l >= 4 && !strcmp(nm + l - 4, ".off")) continue;
		if (!strcmp(nm, "00-update")) continue;
		char p[1400]; struct stat st;
		snprintf(p, sizeof p, "%s/%s/Ui/chr_icon.cat", dir, nm);
		if (stat(p, &st) || !S_ISREG(st.st_mode)) continue;
		snprintf(p, sizeof p, "%s/%s.off", dir, nm);
		if (!stat(p, &st)) continue;   /* mod OFF */
		snprintf(names[n], sizeof names[n], "%s", nm);
		n++;
	}
	closedir(dp);
	qsort(names, (size_t)n, sizeof names[0], fb_av_cmp_str);
	return n;
}
/* sidik sumber saat ini (kandidat mod + ukuran/mtime + kesiapan
 * semua karakter DLC + index patch bila Sonsaku/Ryofu/Kan'u
 * siap): UI membandingkan berkala, avatar dimuat ulang
 * saat mod ditoggle/diganti atau registrasi DLC berubah di
 * sesi yang sama (atlas lama yang dimuat sebelum karakter DLC
 * siap tidak memuat selnya). 0 = base Chunk murni (tidak ada
 * kandidat mod, tidak ada karakter DLC siap). */
static unsigned fb_avatar_source_key(const char *fs) {
	static char names[128][72];
	const int n = fb_av_mod_candidates(fs, names, 128);
	const int ayame = fb_ui_ayame_ready(), ryofu = fb_ui_ryofu_ready();
	const int sonsaku = fb_ui_sonsaku_ready();
	const int ayane = fb_ui_ayane29_ready(), rin = fb_ui_rin_ready();
	const int daidoji = fb_ui_daidoji_ready();
	const int kanu = fb_ui_kanu_ready();
	const int naraku = fb_ui_naraku_ready();
	const int kagura = fb_ui_kagura_ready();
	unsigned h = 2166136261u;
	h = (h ^ (unsigned)(ayame ? 28 : 0)) * 16777619u;
	h = (h ^ (unsigned)(ryofu ? 31 : 0)) * 16777619u;
	h = (h ^ (unsigned)(sonsaku ? 30 : 0)) * 16777619u;
	h = (h ^ (unsigned)(ayane ? 29 : 0)) * 16777619u;
	h = (h ^ (unsigned)(rin ? 26 : 0)) * 16777619u;
	h = (h ^ (unsigned)(daidoji ? 25 : 0)) * 16777619u;
	h = (h ^ (unsigned)(kanu ? 32 : 0)) * 16777619u;
	h = (h ^ (unsigned)(naraku ? 33 : 0)) * 16777619u;
	h = (h ^ (unsigned)(kagura ? 34 : 0)) * 16777619u;
	if (ryofu || sonsaku || kanu) {
		char p[1400]; struct stat st;
		snprintf(p, sizeof p,
		         "%s/repatch/00-update/Fnames/filename.bin", fs);
		const long long sz = !stat(p, &st) ? (long long)st.st_size : -1;
		const long long mt = !stat(p, &st) ? (long long)st.st_mtime : -1;
		h = (h ^ (unsigned)sz) * 16777619u;
		h = (h ^ (unsigned)(sz >> 32)) * 16777619u;
		h = (h ^ (unsigned)mt) * 16777619u;
		h = (h ^ (unsigned)(mt >> 32)) * 16777619u;
	}
	for (int i = 0; i < n; i++) {
		char p[1400]; struct stat st;
		snprintf(p, sizeof p, "%s/repatch/%s/Ui/chr_icon.cat", fs, names[i]);
		const long long sz = !stat(p, &st) ? (long long)st.st_size : -1;
		const long long mt = !stat(p, &st) ? (long long)st.st_mtime : -1;
		for (const char *s = names[i]; *s; s++)
			h = (h ^ (unsigned char)*s) * 16777619u;
		h = (h ^ (unsigned)sz) * 16777619u;
		h = (h ^ (unsigned)(sz >> 32)) * 16777619u;
		h = (h ^ (unsigned)mt) * 16777619u;
		h = (h ^ (unsigned)(mt >> 32)) * 16777619u;
	}
	return (n || ayame || ryofu || sonsaku || ayane || rin ||
	        daidoji || kanu || naraku || kagura) ? (h ? h : 1) : 0;
}
/* supplement HANYA sel Sonsaku pl30/Ryofu pl31/Kan'u pl32
 * dari chr_icon patch pengguna (00-update, entri Chunk33
 * idx3 di data Nelliel): per id hanya bila karakter itu siap
 * dan sumber utama (mod pemenang/base) tidak punya ikon
 * aslinya -- base/mod pl30/pl31/pl32 placeholder transparan
 * identik. Satu kali baca chr_icon patch untuk ketiga sel.
 * Sel lain tidak disentuh (Daidoji/Rin/Ayame/Ayane/Naraku/
 * Kagura dari sumber utama utuh). Gagal = bit tetap kosong,
 * UI menggambar inisial. */
static void fb_av_supplement_patch(const char *fs, FbAvatarAtlas *at) {
	const int want30 = fb_ui_sonsaku_ready() &&
		!(at->loaded_mask & (1ull << 30));
	const int want31 = fb_ui_ryofu_ready() &&
		!(at->loaded_mask & (1ull << 31));
	const int want32 = fb_ui_kanu_ready() &&
		!(at->loaded_mask & (1ull << 32));
	if (!want30 && !want31 && !want32) return;
	char root[1200], err[160] = "";
	snprintf(root, sizeof root, "%s/repatch/00-update", fs);
	size_t len;
	uint8_t *d = fb_extract_internal_root(root, "Ui/chr_icon.cat",
	                                      &len, err, sizeof err);
	if (!d) return;
	int filled30 = 0, filled31 = 0, filled32 = 0;
	if (want30)
		filled30 = !fb_av_parse_cat_id(d, len, at, 30) &&
			(at->loaded_mask & (1ull << 30));
	if (want31)
		filled31 = !fb_av_parse_cat_id(d, len, at, 31) &&
			(at->loaded_mask & (1ull << 31));
	if (want32)
		filled32 = !fb_av_parse_cat_id(d, len, at, 32) &&
			(at->loaded_mask & (1ull << 32));
	if (filled30 || filled31 || filled32) {
		char suffix[48] = " +patch";
		int any = 0;
		if (filled30) { strcat(suffix, any ? "/pl30" : " pl30"); any = 1; }
		if (filled31) { strcat(suffix, any ? "/pl31" : " pl31"); any = 1; }
		if (filled32) { strcat(suffix, any ? "/pl32" : " pl32"); any = 1; }
		const size_t sl = strlen(at->source);
		snprintf(at->source + sl, sizeof at->source - sl,
		         "%s", suffix);
	}
	free(d);
}
/* 0 = atlas terisi (at->rgba milik pemanggil, free sendiri);
 * -1 = tidak ada sumber valid, at->rgba NULL, UI pakai inisial. */
static int fb_avatar_load(const char *fs, FbAvatarAtlas *at) {
	memset(at, 0, sizeof *at);
	snprintf(at->source, sizeof at->source, "-");
	at->rgba = (uint8_t *)calloc((size_t)FB_AV_W * FB_AV_H, 4);
	if (!at->rgba) return -1;
	int primary = -1;
	{
		static char names[128][72];
		const int n = fb_av_mod_candidates(fs, names, 128);
		for (int i = 0; i < n; i++) {
			char p[1400], src[160], err[128] = "";
			snprintf(p, sizeof p, "%s/repatch/%s/Ui/chr_icon.cat",
			         fs, names[i]);
			size_t len;
			uint8_t *d = fb_read_whole(p, "Ui/chr_icon.cat", &len,
			                           err, sizeof err);
			if (!d) continue;
			snprintf(src, sizeof src, "mod %s", names[i]);
			const int ok = fb_av_try_bytes(d, len, src, at);
			free(d);
			if (!ok) { primary = 0; break; }
		}
	}
	/* base: entri Chunk data impor pengguna (filename.bin efektif) */
	if (primary) {
		char err[160] = "";
		size_t len;
		uint8_t *d = fb_extract_internal(fs, "Ui/chr_icon.cat", &len,
		                                 err, sizeof err);
		if (d) {
			const int ok = fb_av_try_bytes(d, len, "base Chunk", at);
			free(d);
			if (!ok) primary = 0;
		}
	}
	if (!primary) {
		fb_av_supplement_patch(fs, at);
		return 0;
	}
	free(at->rgba);
	at->rgba = NULL;
	at->loaded_mask = 0;
	return -1;
}
#endif
