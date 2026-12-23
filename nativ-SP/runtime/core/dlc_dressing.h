/* Roster dressing/Ganti Karakter + guard equip + sanitasi save
 * karakter DLC (2026-12-21). Logika murni, tanpa guest memory:
 * hook di packs/PCSE00787/hooks.c membaca/menulis RAM guest lalu
 * memanggil fungsi di sini; test host dlc_dressing_test.c
 * menguji persis kode yang sama.
 *
 * Bukti: audit-dressing-roster-dlc-20261221 (builder roster
 * fn_8116a508 berhenti di Sayuri27, list u16 obj+0x4e0 kapasitas
 * 48, count obj+0x5f4 bit3-10, sentinel list[count]=0 dibaca
 * pembaca index<=count; builder kategori fn_81196a14 kategori0
 * tabel 35 entri gate flag karakter; part loader fn_8107b274
 * r1=equip r2=karakter) + audit-dressing-saveoff-20261221
 * (hook fn_8107de10 sebelum validator/selected-check guest;
 * flag25/26 persisten di save, 28-34 di-clear guest; record
 * equip inert, jangan disentuh) + registrasi lengkap
 * Daidoji25/Rin26/Ayame28/Ayane29/Sonsaku30/Ryofu31/Kan'u32/
 * Naraku33/True Kagura34 terkunci _00 (ready flag repatch.h).
 *
 * ready_mask uint64: bit pl (pl sampai 34) = toggle DLC ON + registrasi atomik
 * karakter itu siap. OFF/gagal/mod membatalkan = bit 0.
 * Sayuri27 karakter base, tidak pernah disentuh di sini. */
#pragma once
#include <stdint.h>
#include <string.h>

#define DLC_DRESSING_CHARS_N 9
static const int dlc_dressing_chars[DLC_DRESSING_CHARS_N] = {
	25, 26, 28, 29, 30, 31, 32, 33, 34
};
/* Master kostum aman per karakter (equip f0/f1 _00 terdaftar):
 * Daidoji Ninja25=66, Rin Ninja26=68, Ayame Ninja27=69,
 * Ayane Ninja28=70, Sonsaku Ninja29=71, Ryofu Ninja30=72,
 * Kan'u Ninja31=73, Naraku FreeCos90=164, Kagura FreeCos92=166.
 * Dipakai mengganti master tak terdaftar di equip guard. */
static const int dlc_dressing_safe_master[DLC_DRESSING_CHARS_N] = {
	66, 68, 69, 70, 71, 72, 73, 164, 166
};

static inline int dlc_dressing_is_char(int pl) {
	for (int i = 0; i < DLC_DRESSING_CHARS_N; i++)
		if (dlc_dressing_chars[i] == pl) return 1;
	return 0;
}
static inline int dlc_dressing_ready(uint64_t ready_mask, int pl) {
	return dlc_dressing_is_char(pl) &&
	       (ready_mask & (1ull << pl)) != 0;
}
/* Flag unlock karakter guest (word flag id pl: word pl/32,
 * bit pl%32; basis 0x8199253c di hooks.c): grid Ganti
 * Karakter fn_811bce96 bound cursor 34 tetapi melewati
 * karakter yang flag-nya 0, builder roster fn_8116a508
 * membaca flag25/26/27. Flag28-34 di-clear guest tiap load
 * dan registrasi bisa baru lengkap sesudah hook stagec,
 * jadi flag wajib di-refresh dari ready_mask di titik pakai
 * (builder roster + navigasi grid), bukan hanya stagec:
 * vc212 roster count25->32 added7 tetapi scroll berhenti
 * Ayame28 karena flag29-34 masih 0 di grid. Siap -> set,
 * tidak siap -> clear (OFF/gagal: placeholder tidak tampil),
 * bit lain (base/Sayuri27/kostum) utuh. words[2] = word
 * id0-31 + id32-63. Return jumlah bit diubah. */
static inline int dlc_dressing_unlock_flags(uint64_t ready_mask,
                                            uint32_t words[2],
                                            int *set, int *cleared) {
	if (set) *set = 0;
	if (cleared) *cleared = 0;
	if (!words) return 0;
	int changed = 0;
	for (int i = 0; i < DLC_DRESSING_CHARS_N; i++) {
		const int pl = dlc_dressing_chars[i];
		const uint32_t bit = 1u << (pl & 31);
		uint32_t *word = &words[pl >> 5];
		if (dlc_dressing_ready(ready_mask, pl)) {
			if (!(*word & bit)) {
				*word |= bit; changed++;
				if (set) (*set)++;
			}
		} else if (*word & bit) {
			*word &= ~bit; changed++;
			if (cleared) (*cleared)++;
		}
	}
	return changed;
}
/* Log aktivasi grid wajib terlihat walau refresh nol
 * perubahan: vc213 flag sudah disetel stagec (dlc-saveoff
 * set=9, kategori0 guest count30 membuktikan flag29-34
 * terbaca di dressing) sehingga log hanya-saat-berubah
 * menghasilkan nol baris dlc-grid-flags dan aktivasi hook
 * tidak bisa dibedakan dari hook tidak engage. 64 panggilan
 * grid pertama selalu dilog (dir/cursor/karakter/flag/mask
 * di hooks.c), sesudahnya hanya bila flag berubah. */
static inline int dlc_dressing_grid_log_wanted(long call_index,
                                               int changed) {
	return changed != 0 || (call_index >= 0 && call_index < 64);
}
static inline int dlc_dressing_safe_master_of(int pl) {
	for (int i = 0; i < DLC_DRESSING_CHARS_N; i++)
		if (dlc_dressing_chars[i] == pl)
			return dlc_dressing_safe_master[i];
	return -1;
}

/* Menu Pra/Pasca-Transformasi dressing (video vc214:
 * True Kagura header hanya "Ganti", Ryona base ada
 * Pra/Pasca; equip 868 BUKAN penyebabnya). Gate guest
 * fn_8107bede(pl) = karakter satu-set kostum: tbb
 * 0x8107bee8 char20-34 = 1 untuk Jasmine20, Sayuri27,
 * Ayame28, Ayane29, Sonsaku30, Ryofu31, Kan'u32,
 * Naraku33, True Kagura34; 0 untuk base0-19,21-24 +
 * Daidoji25 + Rin26 (decode ELF 2026-12-22). Caller:
 * builder slot fn_811965be mode3 (set f0) label
 * text339 "Ganti" bila bede, text112 Pra bila tidak;
 * mode2 (set f1) label text111 Pasca; controller
 * fn_8119be42 L/R halaman melewati halaman1/3 bila
 * bede; fn_8119d306 menggelapkan elemen UI1/3 bila
 * bede; input fn_81198332 + draw fn_811977a0 style
 * lingerie +4 bila bede. Jadi base v1.00 memperlakukan
 * Ayame/Naraku/Kagura sebagai satu-set walau data
 * patch mereka Tenshin (cosinfo Ayame1/69,
 * Naraku24/164, Kagura25/166, anim Tenshin/Frantic
 * ada), persis Daidoji21/66 + Rin23/68 yang bede=0.
 * Ayane/Sonsaku/Ryofu/Kan'u memang tanpa Tenshin
 * (cosinfo f0=f1=Ninja) dan Jasmine/Sayuri satu-set
 * base: bede mereka utuh. Fix: hook fn_8107bede
 * return0 hanya Ayame28/Naraku33/Kagura34 siap
 * (toggle DLC ON + registrasi lengkap); OFF/tidak
 * siap/karakter lain fn asli persis. End-state:
 * halaman Pra (mode3, f0) + Pasca (mode2, f1) dua-
 * duanya terjangkau L/R, label Pra/Pasca, elemen
 * UI1/3 tidak digelapkan, lingerie tanpa +4. */
static inline int dlc_dressing_single_set_guest(int pl) {
	return pl == 20 || (pl >= 27 && pl <= 34);
}
static inline int dlc_dressing_bede_override(int pl,
                                             uint64_t ready_mask) {
	return (pl == 28 || pl == 33 || pl == 34) &&
	       dlc_dressing_ready(ready_mask, pl);
}
static inline int dlc_dressing_single_set(int pl,
                                          uint64_t ready_mask) {
	return dlc_dressing_single_set_guest(pl) &&
	       !dlc_dressing_bede_override(pl, ready_mask);
}
/* Akar visual NK masih Ninja vc219 (log builder Uniform
 * engage, visual HP Ninja): builder dressing/H
 * fn_810eca58 menerima form di stack arg caller.
 * form=-1 = "form default karakter": guest switch
 * pl-20 memaksa karakter satu-set (20,27-34) ke
 * form=1 transform/Ninja, lain form=0 normal.
 * Hook bede membuat UI dua-set, tetapi caller
 * form=-1 tetap membangun set transform. Fix
 * sempit NK saja: pl33/34 siap + form=-1 -> form=0
 * (Pra/Uniform). Form eksplisit 0/1/2 (Pra/Pasca)
 * tidak disentuh; OFF/tidak siap/karakter lain
 * asli persis. Ayame28 tidak diperluas (diskip
 * Nelliel untuk sekarang). */
static inline int dlc_dressing_nk_form_default_override(
        int pl, int form, uint64_t ready_mask) {
	return form == -1 && (pl == 33 || pl == 34) &&
	       dlc_dressing_ready(ready_mask, pl);
}
/* Spawn Free Battle NK: cast state 1/2 = Tenshin
 * (visual Ninja) sebelum aksi Tenshin group15/sub7
 * pernah jalan = spawn satu-set guest, bukan
 * transform pemain. Koreksi sekali per cast/
 * generasi di hooks.c (state->0, byte638->0);
 * sesudah itu Tenshin manual tidak disentuh.
 * State 0/5 normal, 3/4 Frantic, aksi Tenshin
 * aktif: tidak dikoreksi. */
static inline int dlc_dressing_nk_spawn_state_fix(
        int pl, int state, int group, int sub,
        uint64_t ready_mask) {
	return (pl == 33 || pl == 34) &&
	       dlc_dressing_ready(ready_mask, pl) &&
	       (state == 1 || state == 2) &&
	       !(group == 15 && sub == 7);
}
/* NK masih Ninja vc220: builder membangun sl0 Uniform
 * DAN sl1 Ninja sekaligus; yang tampil ditentukan
 * setter form/state awal cast. Daidoji25/Rin26 dua-set
 * di kode base (bede0, form default0) spawn state0;
 * NK dua-set hanya di data patch, kode base satu-set
 * menyetel transform saat spawn. Koreksi begin-frame
 * vc220 menulis cast+0x654/+0x638 sesudah visibility
 * dibangun, tanpa fn_810ee470 (parts+0x44 + visibility
 * sl0/sl1), jadi visual tetap sl1. Fix meniru jalur
 * Daidoji/Rin di setter-nya sendiri: hook
 * fn_810ee470(parts,byte), fn_810b2288(cast,state),
 * fn_810b1c7c(cast,byte); panggilan pertama per
 * cast/parts+generation sesi Free Battle dengan nilai
 * transform (byte1 / state1-2) dipaksa 0 sebelum fn
 * asli, persis spawn normal. Sekali per objek: Tenshin
 * manual sesudah spawn utuh. Aksi Tenshin 15/7 aktif,
 * OFF/tidak siap, di luar sesi, pl lain: asli persis.
 * Ayame28 tidak diperluas (diskip Nelliel). */
static inline int dlc_dressing_nk_setter_force_normal(
        int pl, int value, int is_state, int group, int sub,
        uint64_t ready_mask, int session_active,
        int already_forced) {
	if (!session_active || already_forced) return 0;
	if (group == 15 && sub == 7) return 0;
	if (is_state)
		return dlc_dressing_nk_spawn_state_fix(
		    pl, value, group, sub, ready_mask);
	return (pl == 33 || pl == 34) &&
	       dlc_dressing_ready(ready_mask, pl) && value == 1;
}

/* Roster dressing: list hasil builder guest (count entri,
 * kapasitas capacity termasuk slot sentinel). Buang karakter
 * DLC yang tidak siap (25/26 bisa masuk builder dari flag save
 * persisten walau DLC OFF/gagal; 28-34 tidak pernah dibangun
 * guest, dibuang juga bila entah bagaimana ada), lalu append
 * karakter siap urutan numerik yang belum ada (dedupe 25/26
 * builder base). Urutan entri base tidak diubah. Sentinel
 * list[count]=0 selalu ditulis. Return count baru, atau -1
 * tanpa mengubah apa pun bila count/kapasitas tidak masuk akal
 * (gagal tertutup: roster guest apa adanya). */
static inline int dlc_dressing_roster(int16_t *list, int count,
                                      int capacity,
                                      uint64_t ready_mask,
                                      int *added, int *removed) {
	if (added) *added = 0;
	if (removed) *removed = 0;
	if (!list || count < 0 || capacity < 2 || count > capacity - 1)
		return -1;
	int n = 0, rem = 0;
	for (int i = 0; i < count; i++) {
		const int pl = list[i];
		if (dlc_dressing_is_char(pl) &&
		    !dlc_dressing_ready(ready_mask, pl)) {
			rem++;
			continue;
		}
		list[n++] = list[i];
	}
	int add = 0;
	for (int i = 0; i < DLC_DRESSING_CHARS_N; i++) {
		const int pl = dlc_dressing_chars[i];
		if (!dlc_dressing_ready(ready_mask, pl)) continue;
		int dup = 0;
		for (int j = 0; j < n; j++)
			if (list[j] == pl) dup = 1;
		if (dup || n >= capacity - 1) continue; /* sisakan sentinel */
		list[n++] = (int16_t)pl;
		add++;
	}
	list[n] = 0;   /* sentinel: pembaca guest membaca list[count] */
	if (added) *added = add;
	if (removed) *removed = rem;
	return n;
}

/* Kategori0 dressing = panel "Karakter" (label text120,
 * screenshot vc214), BUKAN daftar uniform: builder
 * fn_81196a14 meng-enumerasi tabel roster 35 entri
 * 0x813a9c98 gate flag karakter + gate partner
 * vtable+0x330 fn_81199cc0 (partner di save+0x39e94..9c
 * dilewati kecuali = obj+0x4d0 karakter aktif) +
 * fn_8107bf10 mengecualikan Sayuri27; draw fn_811978b6
 * menulis nama karakter entri list[offset+row]; confirm
 * fn_81198a6a kategori0 sukses iff entri terpilih !=
 * obj+0x4d0 (ganti karakter), lalu state obj+0x454=2.
 * Filter lama membuang 29-34 sesudah builder + refresh UI
 * ekor builder (baris fn_81196ef2, posisi cursor
 * fn_81198c1e, gambar nama fn_8119743c) selesai: count
 * 30->24, cursor bound count berhenti Ayame28 di baris
 * bawah, scrollbar/nama widget basi count30 (ghost
 * Yumi/Murakumo/Ikaruga tumpang tindih di screenshot).
 * Roster panel ini: karakter DLC siap dipertahankan/
 * di-append urutan numerik (dedupe; partner yang memang
 * dieksklusi guest tidak di-append, persis perilaku base),
 * DLC tidak siap dibuang (OFF = base persis), entri base
 * utuh. Kapasitas list guest 0x200 byte = 256 entri
 * (obj+0x46c, fn_81194d56). Return count baru / -1. */
static inline int dlc_dressing_cat0_roster(int16_t *list, int count,
                                           int capacity,
                                           uint64_t ready_mask,
                                           const int32_t partners[3],
                                           int32_t current,
                                           int *added, int *removed) {
	if (added) *added = 0;
	if (removed) *removed = 0;
	if (!list || count < 0 || capacity < 1 || count > capacity)
		return -1;
	int n = 0, rem = 0;
	for (int i = 0; i < count; i++) {
		const int pl = list[i];
		if (dlc_dressing_is_char(pl) &&
		    !dlc_dressing_ready(ready_mask, pl)) {
			rem++;
			continue;
		}
		list[n++] = list[i];
	}
	int add = 0;
	for (int i = 0; i < DLC_DRESSING_CHARS_N; i++) {
		const int pl = dlc_dressing_chars[i];
		if (!dlc_dressing_ready(ready_mask, pl)) continue;
		int dup = 0;
		for (int j = 0; j < n; j++)
			if (list[j] == pl) dup = 1;
		if (dup || n >= capacity) continue;
		/* Gate partner guest fn_81199cc0 + obj+0x4d0:
		 * partner bukan karakter aktif memang tidak
		 * ditawarkan panel ini, untuk base maupun DLC. */
		int partner = 0;
		if (partners)
			for (int j = 0; j < 3; j++)
				if (partners[j] == pl) partner = 1;
		if (partner && pl != current) continue;
		list[n++] = (int16_t)pl;
		add++;
	}
	if (added) *added = add;
	if (removed) *removed = rem;
	return n;
}
/* Navigasi list vertikal panel Karakter fn_81197f76 dpad
 * bawah (repeat mask4): cursor obj+0x474 baris dalam
 * halaman, offset obj+0x470, halaman9, baris tampil
 * obj+0x460 = min(9,count) (fn_81196ef2), cursor maks
 * obj+0x188 = baris-1, min obj+0x184. Cursor+1 melewati
 * maks: count<=9 clamp; offset<count-9 -> offset+1,
 * cursor=maks; selain itu wrap offset0/cursor0. Bound
 * satu-satunya count obj+0x468: count24 hasil filter lama
 * berhenti di entri terakhir Ayame28, count dengan DLC
 * siap lanjut Ayane29..True Kagura34. */
static inline void dlc_dressing_list_down(int count, int *offset,
                                          int *cursor) {
	const int rows = count < 9 ? (count < 1 ? 1 : count) : 9;
	const int max_row = rows - 1;
	int cur = *cursor + 1, off = *offset;
	if (cur > max_row) {
		if (count <= 9) {
			/* clamp di bawah */
		} else if (off < count - 9) {
			off++;
			cur = max_row;
		} else {
			off = 0;
			cur = 0;
		}
	}
	if (cur < 0 || cur > max_row) cur = max_row;
	*offset = off;
	*cursor = cur;
}
/* Confirm panel Karakter fn_81198a6a kategori0: sukses
 * (ganti karakter, state obj+0x454=2 via fn_811957f2)
 * iff entri terpilih list[offset+cursor] != karakter
 * aktif obj+0x4d0; memilih karakter aktif = ditolak. */
static inline int dlc_dressing_cat0_can_select(int selected,
                                               int32_t current) {
	return selected != current;
}

/* Pemilik master kostum DLC terdaftar _00: master -> pl, atau
 * -1 bila bukan master DLC / tidak terdaftar.
 * Uniform25=21/Ninja25=66 Daidoji, Uniform26=23/Ninja26=68 Rin,
 * Uniform28=25/Ninja27=69 Ayame (kategori dressing; master25
 * yang sama adalah f0 normal True Kagura, khusus pl34 di
 * guard bawah), Ninja28=70 Ayane, Ninja29=71 Sonsaku,
 * Ninja30=72 Ryofu, Ninja31=73 Kan'u, Uniform27=24 +
 * FreeCos90/91=164/165 Naraku, FreeCos92/93=166/167 Kagura.
 * Builder fn_8107b274: file id H=973+master%174+
 * (master/174)*348, jadi master24->Uniform27_00,
 * master25->Uniform28_00, bukan Uniform33/34.
 * Uniform25a=22/Ninja25a=67 + Uniform29/30/31=26/27/28 tidak
 * terdaftar/absen: bukan pemilik, diganti master aman. */
static inline int dlc_dressing_master_owner(int master) {
	switch (master) {
	case 21: case 66: return 25;
	case 23: case 68: return 26;
	case 25: case 69: return 28;
	case 70: return 29;
	case 71: return 30;
	case 72: return 31;
	case 73: return 32;
	case 24: case 164: case 165: return 33;
	case 166: case 167: return 34;
	default: return -1;
	}
}
static inline int dlc_dressing_master_unregistered(int master) {
	/* Uniform25a/Ninja25a + Uniform29/30/31: descriptor
	 * placeholder/dummy/absen, tidak pernah di-allowlist. */
	return master == 22 || master == 67 ||
	       master == 26 || master == 27 || master == 28;
}

/* Dress khas karakter DLC di daftar Kostum kategori1
 * (permintaan Nelliel 2026-12-23: semua dress karakter DLC
 * muncul). Tabel kategori1 guest hanya memuat master
 * terpilih 0-65 lalu FreeCos74-173, jadi Uniform/Ninja DLC
 * tidak pernah dienumerasi; FreeCos90/92 Naraku/Kagura
 * tampil hanya karena owned validator bocor ke gate daftar.
 * Injeksi sesudah builder fn_81196a14 kategori1: master
 * terdaftar _00 pemilik siap saja -- Uniform25=21 Daidoji,
 * Uniform26=23 Rin, Uniform27=24 Naraku, Uniform28=25
 * Ayame (juga f0 normal Kagura), Ninja25-31=66,68-73,
 * FreeCos90=164/FreeCos92=166. Uniform29/30/31 (26/27/28)
 * + Uniform25a/Ninja25a (22/67) tidak terdaftar/absen:
 * tidak ditampilkan. FreeCos73/91/93 + 80-89 tetap ditahan.
 * Entri guest yang pemiliknya tidak siap dibuang (OFF =
 * base persis, termasuk 164/166 bocor owned save), entri
 * base/FreeCos lain urutan utuh, dedupe, kapasitas list
 * guest 256 dijaga. Master <74 disisipkan sebelum segmen
 * FreeCos74-173 urut numerik, master >=74 urut di segmen
 * FreeCos. Owned 418+master disetel hook (validator equip
 * tidak mereset pilihan), available 70+master TIDAK dibuka
 * (tidak bocor ke shop). Varian _01-_04 di-clamp guard
 * equip _00 untuk karakter DLC maupun base. */
#define DLC_DRESSING_DRESS_N 13
static const int dlc_dressing_dress_master[DLC_DRESSING_DRESS_N] = {
	21, 23, 24, 25, 66, 68, 69, 70, 71, 72, 73, 164, 166
};
static inline int dlc_dressing_dress_master_ready(
        uint64_t ready_mask, int master) {
	/* master25 Uniform28: pemilik Ayame28, f0 normal
	 * Kagura34; siap bila salah satu siap. */
	if (master == 25)
		return dlc_dressing_ready(ready_mask, 28) ||
		       dlc_dressing_ready(ready_mask, 34);
	const int owner = dlc_dressing_master_owner(master);
	return owner >= 0 && dlc_dressing_ready(ready_mask, owner);
}
static inline int dlc_dressing_is_dress_master(int master) {
	for (int i = 0; i < DLC_DRESSING_DRESS_N; i++)
		if (dlc_dressing_dress_master[i] == master) return 1;
	return 0;
}
static inline int dlc_dressing_cat1_dress(int16_t *list, int count,
                                          int capacity,
                                          uint64_t ready_mask,
                                          int *added, int *removed) {
	if (added) *added = 0;
	if (removed) *removed = 0;
	if (!list || count < 0 || capacity < 1 || count > capacity)
		return -1;
	int n = 0, rem = 0;
	for (int i = 0; i < count; i++) {
		const int master = list[i];
		if (dlc_dressing_is_dress_master(master) &&
		    !dlc_dressing_dress_master_ready(ready_mask,
		                                     master)) {
			rem++;
			continue;
		}
		list[n++] = list[i];
	}
	int add = 0;
	for (int i = 0; i < DLC_DRESSING_DRESS_N; i++) {
		const int master = dlc_dressing_dress_master[i];
		if (!dlc_dressing_dress_master_ready(ready_mask,
		                                     master))
			continue;
		int dup = 0;
		for (int j = 0; j < n; j++)
			if (list[j] == master) dup = 1;
		if (dup || n >= capacity) continue;
		int pos = n;
		for (int j = 0; j < n; j++) {
			if (master < 74 ? list[j] >= 74
			                : list[j] > master) {
				pos = j;
				break;
			}
		}
		for (int j = n; j > pos; j--) list[j] = list[j - 1];
		list[pos] = (int16_t)master;
		n++;
		add++;
	}
	if (added) *added = add;
	if (removed) *removed = rem;
	return n;
}

/* Guard equip di part loader: hanya karakter DLC siap.
 * f0/f1 (normal/transform, equip = variant*174+master):
 * - master tak terdaftar -> master aman karakter ini _00;
 * - master DLC milik karakter yang tidak siap -> master aman
 *   karakter ini _00 (descriptor pemilik placeholder);
 * - master DLC terdaftar varian _01-_04 -> clamp _00
 *   (allowlist hanya _00; validator guest owned per master,
 *   varian tidak dibedakan, jadi guard harus di sini);
 * - master base/FreeCos tahap C (termasuk Wedding146) varian
 *   apa pun utuh: descriptor variannya present + terdaftar.
 * Style f2/f3 Swim/Bura ditangani dlc_dressing_style_guard
 * di bawah (overflow >119 -> badan style%20).
 * Aksesori 10 slot: placement pl25/26 patch belum diserve
 * guest, pl28-34 placeholder/absen -> equip aksesori karakter
 * DLC diblokir (slot -> -1) sampai placement terbukti di HP;
 * kategori aksesori sendiri boleh dibuka guest.
 * Return bitmask aksi: 1=clamp varian, 2=ganti master,
 * 4=aksesori diblokir. Tidak siap/bukan DLC = 0, nol tulis. */
#define DLC_DRESSING_GUARD_CLAMP 1
#define DLC_DRESSING_GUARD_REPLACE 2
#define DLC_DRESSING_GUARD_ACC 4
/* Konversi balik Daidoji S->L transien: guest bc16 menulis
 * equip 22/67 (Uniform/Ninja25a ukuran S) untuk karakter
 * bukan Daidoji, tetapi 25a tidak terdaftar; part loader
 * memuat 21/66 _00 selama builder jalan, record tetap
 * 22/67 (validator bb14 kanonis owned439/484 lolos). */
#define DLC_DRESSING_GUARD_DAIDOJI_S 128
static inline int dlc_dressing_equip_guard(int pl, uint64_t ready_mask,
                                           int32_t f[2],
                                           int32_t acc[10]) {
	if (!dlc_dressing_ready(ready_mask, pl)) return 0;
	int act = 0;
	for (int i = 0; i < 2; i++) {
		const int32_t v = f[i];
		if (v < 0) continue;
		const int variant = v / 174, master = v % 174;
		/* master25 = Uniform28: pemilik dressing Ayame28,
		 * tetapi f0 normal True Kagura pl34; untuk pl34
		 * pemiliknya Kagura sendiri (varian clamp _00,
		 * Ayame tidak disentuh). */
		const int owner = (pl == 34 && master == 25)
			? 34 : dlc_dressing_master_owner(master);
		if ((master == 22 || master == 67) &&
		    dlc_dressing_ready(ready_mask, 25)) {
			f[i] = master == 22 ? 21 : 66;
			act |= DLC_DRESSING_GUARD_DAIDOJI_S;
		} else if (dlc_dressing_master_unregistered(master) ||
		    (owner >= 0 &&
		     !dlc_dressing_dress_master_ready(ready_mask,
		                                      master))) {
			f[i] = dlc_dressing_safe_master_of(pl);
			act |= DLC_DRESSING_GUARD_REPLACE;
		} else if (owner >= 0 && variant > 0) {
			f[i] = master;   /* clamp _01-_04 -> _00 */
			act |= DLC_DRESSING_GUARD_CLAMP;
		}
	}
	for (int i = 0; i < 10; i++) {
		if (acc[i] != -1) {
			acc[i] = -1;
			act |= DLC_DRESSING_GUARD_ACC;
		}
	}
	return act;
}

/* Guard equip karakter base untuk dress DLC daftar
 * Kostum kategori1: dress pemilik siap boleh dipakai
 * karakter base, varian _01-_04 di-clamp _00 (allowlist
 * hanya _00), master tak terdaftar / pemilik tidak siap
 * diganti default cosinfo karakter aktif per slot
 * (f0 Pra / f1 Pasca; tabel f0/f1 base=patch pl0-24,27,
 * descriptor H/L _00 base present, owner -1 semua).
 * Master base/FreeCos varian apa pun utuh, aksesori/
 * rambut/style base tidak disentuh. Hook menulis nilai
 * ini transien RA-aware saja: record/save tidak ditulis
 * permanen, kostum kembali saat pemilik siap lagi. */
static inline int dlc_dressing_is_base_char(int pl) {
	return (pl >= 0 && pl <= 24) || pl == 27;
}
static inline int dlc_dressing_base_safe_master(int pl, int slot) {
	static const int8_t def[28][2] = {
		{0,29},{1,30},{2,31},{1,32},{1,33},{3,34},{4,35},
		{5,37},{6,38},{7,40},{8,41},{8,43},{8,45},{8,47},
		{8,49},{9,50},{10,52},{11,54},{12,56},{12,58},
		{59,59},{15,60},{17,62},{17,63},{17,64},
		{-1,-1},{-1,-1},{13,13}
	};
	if (!dlc_dressing_is_base_char(pl) || slot < 0 || slot > 1)
		return -1;
	return def[pl][slot];
}
static inline int dlc_dressing_base_equip_guard(
        int pl, uint64_t ready_mask, int32_t f[2]) {
	if (!dlc_dressing_is_base_char(pl)) return 0;
	int act = 0;
	for (int i = 0; i < 2; i++) {
		const int32_t v = f[i];
		if (v < 0) continue;
		const int variant = v / 174, master = v % 174;
		const int owner = dlc_dressing_master_owner(master);
		if ((master == 22 || master == 67) &&
		    dlc_dressing_ready(ready_mask, 25)) {
			f[i] = master == 22 ? 21 : 66;
			act |= DLC_DRESSING_GUARD_DAIDOJI_S;
		} else if (dlc_dressing_master_unregistered(master) ||
		    (owner >= 0 &&
		     !dlc_dressing_dress_master_ready(ready_mask,
		                                      master))) {
			f[i] = dlc_dressing_base_safe_master(pl, i);
			act |= DLC_DRESSING_GUARD_REPLACE;
		} else if (owner >= 0 && variant > 0) {
			f[i] = master;
			act |= DLC_DRESSING_GUARD_CLAMP;
		}
	}
	return act;
}

/* Rambut default Naraku pl33 / True Kagura pl34 (vc213 botak):
 * record equip save era base placeholder rambut
 * +0x10/+0x14/+0x18 = -1/-1/-1 dan validator guest tidak
 * mengisinya dari template (hanya mereset rambut >=0 yang
 * tidak owned), jadi part builder fn_8107b274 menulis id
 * rambut -1 dan hr85/hr86 tidak pernah diminta walau
 * descriptor gate 24/24 + flag owned hr85/86 (1051/1052)
 * siap. Template cosinfo patch (disintesis tahap B) =
 * 85/85/-1 resp. 86/86/-1 (f24/f25/f26). Guard part loader
 * ini mengisi persis template itu HANYA bila triple masih
 * placeholder -1/-1/-1 dan karakter siap; rambut kustom
 * apa pun (termasuk sebagian -1) utuh, karakter lain/OFF
 * nol tulis. Berlaku semua konteks part builder: dressing,
 * Free Battle pemain/musuh, story/dojo. Builder memetakan
 * hr85 -> file id 858 H / 958 L, hr86 -> 859/959
 * (hr+0x305/+0x369, disasm fn_8107b4c2). Return bit aksi
 * 8; hook menulis balik equip+0x10/+0x14 saja. */
#define DLC_DRESSING_GUARD_HAIR 8
static inline int dlc_dressing_default_hair(int pl) {
	return pl == 33 ? 85 : pl == 34 ? 86 : -1;
}
static inline int dlc_dressing_hair_guard(int pl, uint64_t ready_mask,
                                          int32_t hair[3]) {
	const int hr = dlc_dressing_default_hair(pl);
	if (hr < 0 || !dlc_dressing_ready(ready_mask, pl))
		return 0;
	if (hair[0] != -1 || hair[1] != -1 || hair[2] != -1)
		return 0;
	hair[0] = hr;
	hair[1] = hr;
	/* hair[2] tetap -1 persis template cosinfo patch */
	return DLC_DRESSING_GUARD_HAIR;
}

/* Daleman bawah Swim/Bura karakter DLC (laporan Nelliel
 * 2026-12-22: daleman bawah tidak kepasang). Part loader
 * guest fn_8107b274 (decode recomp game_part2.c, loop
 * 0x8107b3f2 dua set normal/transform) menulis id part:
 *   SwimH = 2913 + style, SwimL = 3033 + style
 *   BuraH = 2713 + (style % 20) + 20 * master_rec0(f0/f1)
 *   BuraL = 2813 + (style % 20) + 20 * master_rec0(f0/f1)
 * style = equip+0x08/+0x0c (f2/f3). Blok filename base:
 * Bura 2713-2912 (tipe0-4 x badan00-19, H lalu L),
 * Swim 2913-3152 (tipe0-5 x badan00-19), sesudahnya
 * Model/Acc mulai 3153. Jadi style sah base hanya 0-119
 * (tipe*20+badan). Bura selalu wrap badan style%20,
 * Swim tidak: style patch >119 (Daidoji160, Rin121,
 * Naraku122, Kagura123, Ayame124; sync lama NK
 * 164/166) membuat SwimH menunjuk Swim L badan lain
 * dan SwimL menunjuk CAT aksesori kepala -- daleman
 * atas (Bura) kepasang, daleman bawah (Swim pants,
 * tag NTRL BRK0 BRK1 BRK2) tidak, di normal/transform
 * maupun Break. Ayane/Sonsaku/Ryofu/Kan'u style6 dan
 * pilihan dressing kategori2 style0-119 sudah sah dan
 * tidak disentuh. Encoding style patch (filename append
 * Swim/Bura badan20-24 di patch id7203+, CAT geometri
 * identik badan base, beda tekstur warna): style
 * 120-239 = 120 + tipe*20 + (badan-20), jadi Daidoji160
 * = tipe2 badan20, Rin121/Ayame124/Naraku122/Kagura123
 * = tipe0 badan21/24/22/23. Guard ini hanya untuk
 * karakter DLC siap: style120-239 -> style-120 (tipe
 * Swim asli + badan base style%20, badan sama persis
 * dengan Bura yang sudah kepasang; vc214 style%20
 * membuang tipe Daidoji Swim02->Swim00), khusus sync
 * lama Naraku164->2/Kagura166->3 (badan patch
 * 122/123), style>239/style<0 -> style default patch
 * karakter. Hook part loader menulis nilai ini hanya
 * selama fn asli jalan lalu me-restore f2/f3 asli --
 * KECUALI copy equip builder part (di bawah): record
 * equip/save utama tidak ditulis, pembaca f2/f3 lain
 * (gate Frantic Ayame 124) tetap melihat nilai asli.
 * Return bit16.
 *
 * AKAR vc214 masih gagal di HP (decode 2026-12-22):
 * part loader fn_8107b274 BUKAN satu-satunya pembaca
 * equip. Builder part battle fn_810ebda6 (copy equip
 * stack sp+0x44) dan dressing fn_810eca58 (copy equip
 * obj+0x58) memanggil part loader, lalu MENGHITUNG
 * ULANG id Swim langsung dari copy equip f2/f3:
 * sl/sb=2: id=3033/2913+f2, sl/sb=3/4: id=2913/3033
 * +f2/f3 (konstanta 0xa78/0xa00+0x161, fn_81052f34
 * descriptor). Restore f2/f3 sesudah part loader
 * (vc214) membuat builder membaca style patch >119
 * lagi -> SwimL overflow ke Acc, pants tidak pernah
 * masuk part set final, walau out array part loader
 * dan log swimH/L sudah sah. Bura tidak dihitung ulang
 * (dari out array) = atas kepasang, bawah hilang,
 * persis screenshot. Sama untuk f0 NK transien:
 * builder sl=0 menghitung ulang kostum normal dari
 * copy f0. Fix: return-address part loader dari dua
 * builder itu = nilai ternormalisasi DIBIARKAN di copy
 * equip builder selama builder jalan (battle copy
 * stack dibuang; dressing copy obj di-restore hook
 * builder fn_810eca58 sesudah builder selesai, sebelum
 * copy-back/konfirmasi apa pun). Caller lain (record
 * save fn_8107b8c0, preset, preload, tabel runtime)
 * restore persis lama. */
#define DLC_DRESSING_GUARD_STYLE 16
/* RA part loader (lr Thumb) dari builder yang menghitung
 * ulang Swim/kostum dari copy equip sesudah loader:
 * 1=battle fn_810ebda6 call 0x810ebe86, 2=dressing
 * fn_810eca58 call 0x810ecbaa, 0=caller lain. */
static inline int dlc_dressing_builder_ra(uint32_t ra) {
	if (ra == 0x810ebe8bu) return 1;
	if (ra == 0x810ecbafu) return 2;
	return 0;
}
static inline int dlc_dressing_default_style(int pl) {
	switch (pl) {
	case 25: return 40;  /* Daidoji patch160 tipe2 badan0 */
	case 26: return 1;   /* Rin patch121/1 badan1 */
	case 28: return 4;   /* Ayame patch124 badan4 */
	case 29: case 30: case 31: case 32: return 6;
	case 33: return 2;   /* Naraku patch122 badan2 */
	case 34: return 3;   /* Kagura patch123 badan3 */
	default: return -1;
	}
}
static inline int dlc_dressing_style_guard(int pl,
                                           uint64_t ready_mask,
                                           int32_t style[2]) {
	if (!dlc_dressing_ready(ready_mask, pl)) return 0;
	int act = 0;
	for (int i = 0; i < 2; i++) {
		const int32_t v = style[i];
		int32_t want = v;
		if (pl == 33 && v == 164) want = 2;
		else if (pl == 34 && v == 166) want = 3;
		else if (v >= 120 && v <= 239) want = v - 120;
		else if (v > 239 || v < 0)
			want = dlc_dressing_default_style(pl);
		if (want != v) {
			style[i] = want;
			act |= DLC_DRESSING_GUARD_STYLE;
		}
	}
	return act;
}

/* Sentinel equip 868 (log HP vc214 2026-12-22, header
 * save 0x00010006): SEMUA karakter DLC siap f1=868;
 * karakter Tenshin Daidoji/Rin/Ayame/Naraku/Kagura juga
 * f0=868, non-Tenshin Ayane/Sonsaku/Ryofu/Kan'u f0=master
 * Ninja sendiri (70/71/72/73) + style f2=6, f3=122.
 * Style slot sentinel selalu 122 (style patch Naraku,
 * termasuk Kagura yang patch-nya 123). Pola seragam
 * lintas karakter = signature default/placeholder slot
 * yang belum pernah di-equip pengguna, bukan pilihan
 * kostum per karakter.
 * Decode guest: equip=varian*174+master, jadi 868 =
 * varian4 master172; part builder fn_8107b274 file id
 * H=973+172+4*348=2537 / L=2711 = FreeCos98_04_H/L
 * (filename base+patch sama) -- spawn bikini di slot
 * normal maupun transform, bukan Ninja/Uniform.
 * Canonical fn_8107bb14(868,-1)=868 (master172 di luar
 * remap master14-67), validator fn_8107ce7a cek owned
 * flag 418+172=590 (owned FreeCos98 tahap C kita setel)
 * sehingga sentinel lolos validator dan tidak direset
 * ke template cosinfo. Guard vc214 tidak mengenalnya:
 * master172 bukan master DLC/unregistered, Free Battle
 * vc214 menolak record NK 868/868/122/122.
 * Fix: slot f0/f1 yang persis 868 diganti default
 * cosinfo patch karakter itu (f0/f1/f2/f3 template),
 * style slot yang sama hanya bila masih 122 sentinel
 * atau kosong 0 belum ditulis (vc218; style kustom
 * sah 1-119 utuh). Slot lain utuh persis:
 * Wedding146 di slot sebelah tetap pilihan pengguna.
 * Ambigu: FreeCos98_04 yang sengaja dipilih pengguna di
 * karakter DLC tidak bisa dibedakan dari sentinel dan
 * dinormalisasi (sama seperti placeholder f0=0 NK).
 * Hook menulis nilai ini hanya selama builder jalan
 * (builder battle/dressing menghitung ulang kostum dari
 * copy equip, RA-aware seperti style/NK), f0-f3 asli
 * di-restore sesudahnya: record/save tidak ditulis
 * permanen. Tidak siap/bukan DLC = 0, nol tulis.
 * Return bit64. */
#define DLC_DRESSING_EQUIP_SENTINEL 868
#define DLC_DRESSING_GUARD_SENTINEL 64
static inline int dlc_dressing_sentinel_guard(int pl,
                                              uint64_t ready_mask,
                                              int32_t f[2],
                                              int32_t style[2]) {
	if (!dlc_dressing_ready(ready_mask, pl)) return 0;
	/* Default cosinfo patch per karakter DLC:
	 * {f0 normal, f1 transform, f2 style, f3 style}. */
	static const int32_t def[DLC_DRESSING_CHARS_N][4] = {
		{21, 66, 160, 160},   /* Daidoji Uniform25/Ninja25 */
		{23, 68, 121, 1},     /* Rin Uniform26/Ninja26 */
		{1, 69, 124, 124},    /* Ayame Uniform01/Ninja27 */
		{70, 70, 6, 6},       /* Ayane Ninja28 */
		{71, 71, 6, 6},       /* Sonsaku Ninja29 */
		{72, 72, 6, 6},       /* Ryofu Ninja30 */
		{73, 73, 6, 6},       /* Kan'u Ninja31 */
		{24, 164, 122, 122},  /* Naraku Uniform27/FreeCos90 */
		{25, 166, 123, 123},  /* Kagura Uniform28/FreeCos92 */
	};
	int idx = -1;
	for (int i = 0; i < DLC_DRESSING_CHARS_N; i++)
		if (dlc_dressing_chars[i] == pl) idx = i;
	if (idx < 0) return 0;
	int act = 0;
	for (int i = 0; i < 2; i++) {
		if (f[i] != DLC_DRESSING_EQUIP_SENTINEL) continue;
		f[i] = def[idx][i];
		if (style[i] == 122 || style[i] == 0)
			style[i] = def[idx][2 + i];
		act |= DLC_DRESSING_GUARD_SENTINEL;
	}
	return act;
}

/* Equip Naraku/Kagura di part loader (dressing/story/dojo/
 * Free Battle pemain/musuh/mirror; hook fn_8107b274 adalah
 * titik terakhir sebelum part set dibangun, apa pun sumber
 * equip-nya: record save fn_8107b8c0 atau tabel runtime
 * fn_8107c1d0). vc214 HP masih spawn Ninja: pengenalan pola
 * persis vc214 (placeholder 0/0/0/0 atau sync lama
 * f0=f1=master + f2/f3 master/style-patch) terlalu sempit
 * untuk record realistis Nelliel -- style kustom hasil
 * dressing (mis. 164/164/6/6), validator mereset f0 saja
 * (0/164/122/122, owned master24/25 belum disetel),
 * varian _01 master transform (338/340, clamp equip guard
 * mengembalikannya ke master = tetap Ninja), header save
 * lain, f1 kosong. Semua itu lolos guard vc214 / ditolak
 * Free Battle, spawn tetap Ninja atau Mulai ditolak.
 * Aturan baru berbasis signature, bukan tuple persis:
 * f0 adalah slot normal; f0 master transform NK (termasuk
 * varian _01-_04, equip=varian*174+master) tidak pernah
 * bisa dipilih pengguna (enumerasi FreeCos90-93 ditahan),
 * jadi itu signature sync lama/bug, bukan pilihan kustom:
 * f0 -> normal 24 Uniform27/25 Uniform28 selama builder
 * jalan saja (hook me-restore f0-f3 asli sesudahnya,
 * record/save utama tidak ditulis permanen). Placeholder
 * f0=0 dengan f1 0/master -> tuple normal/transform.
 * f1=0 dengan f0 normal -> f1 master transform. Style
 * hanya diganti bila style=master (sync lama) atau
 * placeholder style0; style kustom dressing utuh.
 * f1 kustom (mis. Wedding146 transform) utuh. f0 kustom
 * lain (Wedding146 normal, Uniform pilihan) utuh persis:
 * spawn kostum pilihan pengguna, Tenshin dari f1.
 * Karakter tidak siap/bukan NK = 0, nol tulis.
 * Return bit32.
 *
 * Akar vc218 (log T820 2026-12-22, laporan Nelliel
 * dressing buka lagi langsung mode Ninja): guest dressing
 * Pasca-Transformasi hanya menulis f1 saat browsing
 * (0/174, 0/348, 0/8, 0/171, 0/166, 0/340, ... turun
 * 0/164..0/144 FreeCos70 apron pink), f0 slot normal
 * tidak pernah ditulis (Pra Seragam Hanzo tampil di menu,
 * record f0 tetap 0) dan f2/f3 tetap 0. Guard lama hanya
 * mengenal f0=0 bila f1 0/master, jadi 0/144 lolos
 * act=0: reopen dressing preview langsung Pasca/Ninja
 * (bukan Pra Uniform seperti buka pertama 0/0/0/0 ->
 * 25/166), Free Battle gen2 nk-equip read-only 0/144/0/0
 * dan builder memakai slot Pasca sebagai part normal ->
 * spawn baju Pasca langsung + T-pose/kamera bug. Pola
 * sama pl33 Naraku berpotensi.
 * Perluasan: f0=0 adalah placeholder slot normal yang
 * belum pernah ditulis, apa pun f1 sah (>=0: kosong,
 * master, atau kustom pilihan Pasca pengguna mis. 144/
 * Wedding146) -> f0 normal Uniform27/28 transien, f1
 * kustom dipertahankan persis (preview Pasca dressing
 * tetap f1, tab Pra menampilkan Uniform, battle spawn
 * normal Uniform lalu Tenshin ke f1), style kosong 0/0
 * (belum pernah ditulis juga) -> style patch 122/123
 * (style guard builder 2/3). f1=0 slot transform belum
 * ditulis dengan f0 sah apa pun (normal/kustom) -> f1
 * master, style transform kosong -> style patch, style
 * normal kustom utuh. f0+f1 kustom sah dua-duanya =
 * nol tulis persis lama. Sentinel868 ditangani guard
 * sentinel sebelum guard ini di hook (868/868 ->
 * tuple patch, 868/kustom -> normal + kustom utuh).
 * Nilai negatif bukan signature dikenal: nol tulis. */
#define DLC_DRESSING_GUARD_NK_EQUIP 32
static inline int dlc_dressing_nk_equip_guard(int pl,
                                              uint64_t ready_mask,
                                              int32_t f[2],
                                              int32_t style[2]) {
	if ((pl != 33 && pl != 34) ||
	    !dlc_dressing_ready(ready_mask, pl))
		return 0;
	const int32_t normal = pl == 33 ? 24 : 25;
	const int32_t master = pl == 33 ? 164 : 166;
	const int32_t want_style = pl == 33 ? 122 : 123;
	const int f0_transform = f[0] >= 0 && f[0] % 174 == master;
	/* f0 belum pernah ditulis guest (dressing Pasca hanya
	 * menulis f1): placeholder apa pun f1 sah. */
	const int f0_placeholder = f[0] == 0 && f[1] >= 0;
	/* f1 belum pernah ditulis, f0 sah (normal/kustom). */
	const int f1_missing = f[1] == 0 && f[0] > 0;
	if (!f0_transform && !f0_placeholder && !f1_missing)
		return 0;
	if (f0_transform || f0_placeholder) f[0] = normal;
	if (f[1] == 0) f[1] = master;
	for (int i = 0; i < 2; i++)
		if (style[i] == master ||
		    (f0_placeholder && style[i] == 0) ||
		    (i == 1 && f1_missing && style[i] == 0))
			style[i] = want_style;
	return DLC_DRESSING_GUARD_NK_EQUIP;
}

/* Sanitasi save saat load (hook fn_8107de10, sebelum validator
 * + selected-check guest): karakter DLC tidak siap tidak boleh
 * jadi selected/partner/current dressing (model placeholder).
 * selected/current -> 10 (default guest), partner -> -1.
 * Record equip + preset tidak disentuh sama sekali (inert,
 * byte-identik; equip FreeCos DLC di karakter base direset
 * validator guest sendiri). Guard header save persis
 * 0x00010006 (base) / 0x00010015 (patch v21): header asing =
 * nol tulis. Return jumlah field diubah. */
static inline int dlc_dressing_save_sanitize(uint32_t header,
                                             uint64_t ready_mask,
                                             int32_t *selected,
                                             int32_t *partner1,
                                             int32_t *partner2,
                                             int16_t *current) {
	if (header != 0x00010006u && header != 0x00010015u) return 0;
	int changed = 0;
	for (int i = 0; i < DLC_DRESSING_CHARS_N; i++) {
		const int pl = dlc_dressing_chars[i];
		if (dlc_dressing_ready(ready_mask, pl)) continue;
		if (selected && *selected == pl) {
			*selected = 10; changed++;
		}
		if (partner1 && *partner1 == pl) {
			*partner1 = -1; changed++;
		}
		if (partner2 && *partner2 == pl) {
			*partner2 = -1; changed++;
		}
		if (current && *current == pl) {
			*current = 10; changed++;
		}
	}
	return changed;
}
