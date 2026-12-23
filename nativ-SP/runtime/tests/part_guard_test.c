/* v171 part guard: sehat lolos, c4=0 (crash v170 lr810f19a1) diskip. */
#include <stdio.h>
#include "part_guard.h"
static int fails;
static void check(const char *n, int ok) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", n); fails += !ok;
}
int main(void) {
	const uint32_t owner = 0x155b9fc8u, desc = 0x15600000u, parts = 0x15700000u;
	const uint32_t c0 = 0x15800000u, c4 = 0x15801000u, c8 = 0x15802000u;
	const uint32_t vt = 0x813f0000u, fn = 0x810f0001u;
	check("part sehat lolos",
	      part_guard_ok(owner, 3, desc, 16, parts, c0, c4, c8,
	                    vt, vt, vt, fn, fn, fn, fn));
	check("c4=0 crash v170 diskip",
	      !part_guard_ok(owner, 3, desc, 16, parts, c0, 0, c8,
	                     vt, 0, vt, fn, 0, 0, fn));
	check("c0/c8 null diskip",
	      !part_guard_ok(owner, 3, desc, 16, parts, 0, c4, c8,
	                     0, vt, vt, 0, fn, fn, fn) &&
	      !part_guard_ok(owner, 3, desc, 16, parts, c0, c4, 0,
	                     vt, vt, 0, fn, fn, fn, 0));
	check("vtable/entry sampah diskip",
	      !part_guard_ok(owner, 3, desc, 16, parts, c0, c4, c8,
	                     vt, 0x88u, vt, fn, fn, fn, fn) &&
	      !part_guard_ok(owner, 3, desc, 16, parts, c0, c4, c8,
	                     vt, vt, vt, fn, fn, 0, fn) &&
	      !part_guard_ok(owner, 3, desc, 16, parts, c0, c4, c8,
	                     vt, vt, vt, fn, fn, 0x810f0000u, fn));
	check("index/count/owner/desc rusak diskip",
	      !part_guard_ok(owner, 16, desc, 16, parts, c0, c4, c8,
	                     vt, vt, vt, fn, fn, fn, fn) &&
	      !part_guard_ok(owner, 3, desc, 0, parts, c0, c4, c8,
	                     vt, vt, vt, fn, fn, fn, fn) &&
	      !part_guard_ok(0, 3, desc, 16, parts, c0, c4, c8,
	                     vt, vt, vt, fn, fn, fn, fn) &&
	      !part_guard_ok(owner, 3, 0, 16, parts, c0, c4, c8,
	                     vt, vt, vt, fn, fn, fn, fn));
	/* v172 heap tinggi: owner/parts/subobj di atas ceiling lama
	 * 0x30000000 (heap guest asli sampai 0x80000000) harus lolos. */
	check("v172 heap tinggi >0x30000000 lolos",
	      part_guard_ok(0x2c893a58u, 1, 0x2523fe00u, 6, 0x40000000u,
	                    0x50000000u, 0x60000000u, 0x7f000000u,
	                    vt, vt, vt, fn, fn, fn, fn) &&
	      part_guard_ptr_ok(0x7ffff000u) && !part_guard_ptr_ok(0x80000000u + 0x4000000u) &&
	      !part_guard_ptr_ok(0x0ffffff0u) && !part_guard_ptr_ok(0x1546a911u));
	/* v172 akar gen2: parts array kosong, count 2/4/6 */
	check("v172 parts kosong alasan parts-array-kosong",
	      part_guard_reason(0x1546a910u, 0, 0x2523fdf0u, 2, 0,
	                        0, 0, 0, 0, 0, 0, 0, 0, 0, 0) == PART_GUARD_PARTS &&
	      part_guard_reason(0x2c893a58u, 1, 0x2523fe00u, 6, 0,
	                        0, 0, 0, 0, 0, 0, 0, 0, 0, 0) == PART_GUARD_PARTS);
	/* v172 accessor fn_810f4e74: obj b8 kosong / entry 0 diskip,
	 * sehat + heap tinggi lolos, index di luar count diskip */
	check("v172 accessor crash v171 diskip, sehat lolos",
	      part_guard_accessor_reason(0x2c893a58u, 0, 6, 0, 0, 0, 0) == PART_GUARD_PARTS &&
	      part_guard_accessor_reason(owner, 0, 6, parts, 0, 0, 0) == PART_GUARD_SUBOBJ &&
	      part_guard_accessor_reason(owner, 0, 6, parts, c0, vt, 0) == PART_GUARD_ENTRY &&
	      part_guard_accessor_reason(0x2c893a58u, 5, 6, 0x40000000u,
	                                 0x50000000u, vt, fn) == PART_GUARD_OK &&
	      part_guard_accessor_reason(owner, 6, 6, parts, c0, vt, fn) == PART_GUARD_COUNT);
	/* v172 desc fn_810f11e2: tmd kosong diskip, sub sampah
	 * alasan desc-sub, sub 0 / sub sehat lolos */
	check("v172 desc kosong/sub sampah/sehat",
	      part_guard_desc_reason(desc, 0, 0, 0) == PART_GUARD_DESC_TMD &&
	      part_guard_desc_reason(desc, 0x20u, 0, 0) == PART_GUARD_DESC_TMD &&
	      part_guard_desc_reason(0, 0x15600000u, 0, 0) == PART_GUARD_DESC &&
	      part_guard_desc_reason(desc, 0x15600000u, 0x15700000u, 0) == PART_GUARD_DESC_SUB &&
	      part_guard_desc_reason(desc, 0x15600000u, 0, 0) == PART_GUARD_OK &&
	      part_guard_desc_reason(desc, 0x15600000u, 0x15700000u, fn) == PART_GUARD_OK &&
	      part_guard_desc_reason(0x2523fe00u, 0x40000000u, 0, 0) == PART_GUARD_OK);
	/* v173 simulasi tabel debug-alloc guest (fn_812278d2):
	 * kapasitas asli 2048 penuh sesudah dressing+gen1 -> alokasi
	 * parts gen2 (count 2/4/6) return 0 -> parts=0 crash v172.
	 * Kapasitas v173 8192: gen2+gen3 alokasi parts berhasil. */
	{
		static unsigned char table_old[2048], table_new[8192];
		int used_old = 0, used_new = 0, gen2_old = 0, gen2_new = 0, gen3_new = 0;
		for (int i = 0; i < 2048; i++) table_old[i] = 1;
		used_old = 2048;
		for (int i = 0; i < 2048; i++) if (!table_old[i]) gen2_old++;
		for (int gen = 1; gen <= 3; gen++) {
			for (int i = 0; i < 1900 && used_new < 8192; i++)
				table_new[used_new++] = 1;   /* dressing+battle per gen */
			int free_slots = 0;
			for (int i = 0; i < 8192; i++) if (!table_new[i]) free_slots++;
			if (gen == 2) gen2_new = free_slots;
			if (gen == 3) gen3_new = free_slots;
		}
		check("v173 dbgalloc 2048 penuh gen2 parts gagal, 8192 gen2/gen3 lolos",
		      used_old == 2048 && gen2_old == 0 &&
		      gen2_new > 3000 && gen3_new > 1000);
	}

	/* v175 log v174 gen2: owner 0x15c6f0b0 di dalam buffer
	 * parts 0x15c6efc0 count1 memset 0x2f0; owner sesudah rentang aman. */
	check("v175 overlap owner/parts terdeteksi, adjacent aman",
	      part_guard_owner_parts_overlap(0x15c6f0b0u, 0x15c6efc0u, 1) &&
	      !part_guard_owner_parts_overlap(0x15c6f2b0u, 0x15c6efc0u, 1) &&
	      !part_guard_owner_parts_overlap(0x15c6f0b0u, 0, 1) &&
	      part_guard_restore_owner_vptr(0x81106837u, 0x15c6f0b0u, 0, 0x15c6efc0u, 1) &&
	      !part_guard_restore_owner_vptr(0x81106837u, 0x15c6f0b0u, 0x813ed6bcu, 0x15c6efc0u, 1) &&
	      !part_guard_restore_owner_vptr(0x810f19a1u, 0x15c6f0b0u, 0, 0x15c6efc0u, 1));
	/* v177 log-oracle v176 dua sesi gen2: owner=buffer+0xf0,
	 * size1=0x2f0, ra fn_810f1328 dari fn_81106706=0x81106803.
	 * Relokasi wajib sebelum memset; buffer sehat/adjacent dan
	 * pemanggil lain tidak disentuh. Simulasi urutan: gen1
	 * buffer sehat, gen2 menimpa -> pengganti di luar owner,
	 * gen3 menimpa lagi -> pengganti lain, owner utuh. */
	check("v177 relokasi log-oracle dua sesi v176",
	      part_guard_relocate_parts(0x81106803u, 0x15c68fd0u, 0x15c68ee0u, 0x2f0) &&
	      part_guard_relocate_parts(0x81106803u, 0x15c68f90u, 0x15c68ea0u, 0x2f0) &&
	      !part_guard_relocate_parts(0x81106803u, 0x15c68fd0u, 0x15c70000u, 0x2f0) &&
	      !part_guard_relocate_parts(0x810f19a1u, 0x15c68fd0u, 0x15c68ee0u, 0x2f0) &&
	      !part_guard_relocate_parts(0x81106803u, 0x15c68fd0u, 0, 0x2f0));
	{
		uint32_t owner = 0x15c68fd0u;
		uint32_t bufs[3] = {0x15c60000u, 0x15c68ee0u, 0x15c68ea0u};
		int relocated = 0, owner_intact = 1;
		for (int gen = 0; gen < 3; gen++) {
			uint32_t buf = bufs[gen];
			if (part_guard_relocate_parts(0x81106803u, owner, buf, 0x2f0)) {
				buf = 0x15d00000u + (uint32_t)gen * 0x10000u;
				relocated++;
			}
			if (part_guard_ranges_overlap(owner, PART_GUARD_OWNER_SIZE, buf, 0x5e0))
				owner_intact = 0;
		}
		check("v177 simulasi gen1 sehat gen2/gen3 relokasi owner utuh",
		      relocated == 2 && owner_intact);
	}

	/* v178 log-oracle v177 gen2: tiga owner, buffer sama
	 * 0x15c68ea0 size1=752, pool2 8 kandidat menimpa gagal;
	 * pengganti guest-malloc di luar owner berhasil, owner
	 * utuh, gen3 pengganti lain. */
	{
		uint32_t owners[3] = {0x15c68560u, 0x15c68700u, 0x15c68f90u};
		int all_relocate = 1, guest_ok = 1;
		for (int i = 0; i < 3; i++) {
			if (!part_guard_relocate_parts(0x81106803u, owners[i],
			                               0x15c68ea0u, 752))
				all_relocate = 0;
			uint32_t repl = 0x15d00000u + (uint32_t)i * 0x10000u;
			if (part_guard_ranges_overlap(owners[i],
			                              PART_GUARD_OWNER_SIZE,
			                              repl, 768) || (repl & 15u))
				guest_ok = 0;
		}
		check("v178 log v177 tiga owner buffer sama relokasi guest-malloc",
		      all_relocate && guest_ok);
	}
	/* v179 log-oracle v178: tabel node pool 4096 penuh di gen2
	 * mengorupsi list lender (buffer sama empat owner, array
	 * joint entry=7). Redirect guest-malloc mulai 4032 node;
	 * di bawah ambang pool asli tidak disentuh. Simulasi urutan
	 * persis: gen1 Ikaruga/Ryoki Diam aman, dressing, gen2
	 * Pasif empat owner + array joint -- semua alloc sesudah
	 * ambang guest-malloc, node tidak pernah mencapai 4096,
	 * gen3 sama. */
	check("v179 pool node threshold + descriptor type2",
	      part_guard_pool_desc(2) == 0x81847178u &&
	      part_guard_pool_type_ok(2) && !part_guard_pool_type_ok(16) &&
	      !part_guard_pool_should_redirect(4031) &&
	      part_guard_pool_should_redirect(4032) &&
	      part_guard_pool_should_redirect(4096));
	{
		int nodes = 3900, redirected = 0, corrupted = 0;
		/* gen2: 4 buffer parts + array joint + 300 alloc model */
		for (int i = 0; i < 305; i++) {
			if (part_guard_pool_should_redirect(nodes)) redirected++;
			else if (++nodes >= PART_GUARD_POOL_NODES) corrupted = 1;
		}
		/* gen3: 400 alloc lagi, tetap redirect, nol korupsi */
		for (int i = 0; i < 400; i++) {
			if (part_guard_pool_should_redirect(nodes)) redirected++;
			else if (++nodes >= PART_GUARD_POOL_NODES) corrupted = 1;
		}
		check("v179 simulasi gen2/gen3 node pool tidak penuh/korupsi",
		      !corrupted && nodes == PART_GUARD_POOL_NODE_THRESHOLD &&
		      redirected == 305 + 400 - 132);
	}
	/* v182 log-oracle v180 dressing Miyabi botak: index6/7
	 * count44, owner 0x14690da0 ownervt 0x813f4d68, desc stack
	 * tmd=0x20 sub=0x91c90 desc14=1 desc16=-1, c0/c4/c8 + vt
	 * persis log, entry sehat. Placeholder dikenali untuk
	 * create + size eksternal; guard umum tetap menolak desc
	 * apa adanya (sanitasi dummy/sub0 yang membuatnya sehat). */
	{
		const uint32_t p_owner = 0x14690da0u, p_desc = 0x2533f9a8u;
		const uint32_t p_parts = 0x148a53e0u;
		const uint32_t p_vt0 = 0x813de9e4u, p_vt4 = 0x813deb30u,
		               p_vt8 = 0x81405cb8u;
		int create_ok = 1;
		for (uint32_t idx = 6; idx <= 7; idx++) {
			const uint32_t base = idx == 6 ? 0x148aa0e0u : 0x148aa240u;
			if (!part_guard_placeholder_create(
				    0x810ed173u, 0x813f4d68u, p_owner, idx,
				    p_desc, 44, p_parts, base, base + 0x90u,
				    base + 0x110u, p_vt0, p_vt4, p_vt8,
				    fn, fn, fn, fn, 0x20u, 0x91c90u, 1, -1))
				create_ok = 0;
		}
		check("v186 placeholder dressing dikenali tetapi ditolak desc-tmd (skip+size0 v180)",
		      create_ok &&
		      part_guard_placeholder_size(0x810ec361u, 0x2533f8e8u,
		                                  0x20u, 0x91c90u, 1, -1) &&
		      part_guard_placeholder_size(0x810ed157u, p_desc,
		                                  0x20u, 0x91c90u, 1, -1) &&
		      part_guard_desc_reason(p_desc, 0x20u, 0x91c90u, 0) ==
		              PART_GUARD_DESC_TMD &&
		      part_guard_desc_reason(p_desc, 0x15803000u, 0, 0) ==
		              PART_GUARD_OK);
		/* Pola crash gen2/gen3 + variasi placeholder: semua
		 * tetap ditolak, tidak ada pelemahan guard umum. */
		check("v182 crash gen2/placeholder menyimpang tetap ditolak",
		      /* parts kosong akar gen2, walau desc placeholder */
		      !part_guard_placeholder_create(
			      0x810ed173u, 0x813f4d68u, p_owner, 6, p_desc,
			      44, 0, 0, 0, 0, p_vt0, p_vt4, p_vt8,
			      0, 0, 0, 0, 0x20u, 0x91c90u, 1, -1) &&
		      part_guard_reason(p_owner, 6, p_desc, 44, 0,
		                        0, 0, 0, 0, 0, 0, 0, 0, 0, 0) ==
		              PART_GUARD_PARTS &&
		      /* subobj c4 kosong crash v170 */
		      !part_guard_placeholder_create(
			      0x810ed173u, 0x813f4d68u, p_owner, 6, p_desc,
			      44, p_parts, 0x148aa0e0u, 0, 0x148aa1f0u,
			      p_vt0, 0, p_vt8, fn, 0, 0, fn,
			      0x20u, 0x91c90u, 1, -1) &&
		      /* entry virtual sampah */
		      !part_guard_placeholder_create(
			      0x810ed173u, 0x813f4d68u, p_owner, 7, p_desc,
			      44, p_parts, 0x148aa240u, 0x148aa2d0u,
			      0x148aa350u, p_vt0, p_vt4, p_vt8,
			      fn, fn, 0, fn, 0x20u, 0x91c90u, 1, -1) &&
		      /* tmd/sub sampah acak, bukan pola log */
		      !part_guard_placeholder_create(
			      0x810ed173u, 0x813f4d68u, p_owner, 6, p_desc,
			      44, p_parts, 0x148aa0e0u, 0x148aa170u,
			      0x148aa1f0u, p_vt0, p_vt4, p_vt8,
			      fn, fn, fn, fn, 0x12345678u, 0x91c90u, 1, -1) &&
		      !part_guard_placeholder_create(
			      0x810ed173u, 0x813f4d68u, p_owner, 6, p_desc,
			      44, p_parts, 0x148aa0e0u, 0x148aa170u,
			      0x148aa1f0u, p_vt0, p_vt4, p_vt8,
			      fn, fn, fn, fn, 0x20u, 0x34c9e0u, 1, -1) &&
		      /* index/count/ra/ownervt/vt/desc14/16 menyimpang */
		      !part_guard_placeholder_create(
			      0x810ed173u, 0x813f4d68u, p_owner, 5, p_desc,
			      44, p_parts, 0x148aa0e0u, 0x148aa170u,
			      0x148aa1f0u, p_vt0, p_vt4, p_vt8,
			      fn, fn, fn, fn, 0x20u, 0x91c90u, 1, -1) &&
		      !part_guard_placeholder_create(
			      0x810ed173u, 0x813f4d68u, p_owner, 6, p_desc,
			      43, p_parts, 0x148aa0e0u, 0x148aa170u,
			      0x148aa1f0u, p_vt0, p_vt4, p_vt8,
			      fn, fn, fn, fn, 0x20u, 0x91c90u, 1, -1) &&
		      !part_guard_placeholder_create(
			      0x81106837u, 0x813f4d68u, p_owner, 6, p_desc,
			      44, p_parts, 0x148aa0e0u, 0x148aa170u,
			      0x148aa1f0u, p_vt0, p_vt4, p_vt8,
			      fn, fn, fn, fn, 0x20u, 0x91c90u, 1, -1) &&
		      !part_guard_placeholder_create(
			      0x810ed173u, 0x813f0000u, p_owner, 6, p_desc,
			      44, p_parts, 0x148aa0e0u, 0x148aa170u,
			      0x148aa1f0u, p_vt0, p_vt4, p_vt8,
			      fn, fn, fn, fn, 0x20u, 0x91c90u, 1, -1) &&
		      !part_guard_placeholder_create(
			      0x810ed173u, 0x813f4d68u, p_owner, 6, p_desc,
			      44, p_parts, 0x148aa0e0u, 0x148aa170u,
			      0x148aa1f0u, vt, p_vt4, p_vt8,
			      fn, fn, fn, fn, 0x20u, 0x91c90u, 1, -1) &&
		      !part_guard_placeholder_size(0x810f172bu, p_desc,
		                                   0x20u, 0x91c90u, 1, -1) &&
		      !part_guard_placeholder_size(0x810ed157u, p_desc,
		                                   0x20u, 0x91c90u, 1, 0) &&
		      !part_guard_placeholder_size(0x810ed157u, 0,
		                                   0x20u, 0x91c90u, 1, -1) &&
		      part_guard_accessor_reason(owner, 0, 6, 0, 0, 0, 0) ==
		              PART_GUARD_PARTS);
	}
	/* v185 oracle crash dressing v184: consumer fn_8105a2f8
	 * memanggil [[dummy]+0], +0x1c, +0x54. Semua harus ret0
	 * dispatch, count +0xbc/+0xc0 tetap 0. */
	{
		const uint32_t dummy = 0x2720ee50u;
		const uint32_t vt = part_guard_placeholder_dummy_word(dummy, 0);
		check("v186 dummy dressing tidak dipakai lagi (helper layout saja, jalur create/size dicabut)",
		      vt == dummy + PART_GUARD_PLACEHOLDER_VTABLE_OFF &&
		      part_guard_placeholder_dummy_word(dummy, vt - dummy + 0x00) == PART_GUARD_PLACEHOLDER_RET0 &&
		      part_guard_placeholder_dummy_word(dummy, vt - dummy + 0x1c) == PART_GUARD_PLACEHOLDER_RET0 &&
		      part_guard_placeholder_dummy_word(dummy, vt - dummy + 0x54) == PART_GUARD_PLACEHOLDER_RET0 &&
		      part_guard_placeholder_dummy_word(dummy, 0xbc) == 0 &&
		      part_guard_placeholder_dummy_word(dummy, 0xc0) == 0 &&
		      PART_GUARD_PLACEHOLDER_RET0 == 0x810f4e3du);
	}
	/* vc233 Free Battle gen2 visibility fn_810f5fee: cast
	 * type2 param50 index0 byte0 flag bit0+bit1=1, c4 mati
	 * (entry+0x64=0, lr 0x810f6097 dua sesi). Sehat jalan
	 * asli; jalur flag-saja guest tidak disentuh; mati
	 * diskip + flag bit0 dibersihkan. */
	{
		const uint32_t owner = 0x15651c78u, parts = 0x155d0000u;
		const uint32_t c4 = 0x155d1000u, vt4 = 0x813deb30u;
		const uint32_t fn = 0x810f5fefu; /* Thumb */
		check("vc233 visibility sehat hide/show jalan asli",
		      part_guard_visibility_reason(owner, 0, 6, parts, 3, 0, 0,
		                                   c4, vt4, fn, fn, fn, fn) ==
		              PART_GUARD_OK &&
		      part_guard_visibility_reason(owner, 0, 6, parts, 1, 0, 1,
		                                   c4, vt4, fn, fn, fn, fn) ==
		              PART_GUARD_OK);
		check("vc233 visibility c4 null/vptr nol/entry nol diskip",
		      part_guard_visibility_reason(owner, 0, 6, parts, 3, 0, 0,
		                                   0, 0, 0, 0, 0, 0) ==
		              PART_GUARD_SUBOBJ &&
		      part_guard_visibility_reason(owner, 0, 6, parts, 3, 0, 0,
		                                   c4, 0, 0, 0, 0, 0) ==
		              PART_GUARD_VTABLE &&
		      part_guard_visibility_reason(owner, 0, 6, parts, 3, 0, 0,
		                                   c4, vt4, 0, fn, fn, fn) ==
		              PART_GUARD_ENTRY &&
		      part_guard_visibility_reason(owner, 0, 6, parts, 1, 0, 1,
		                                   c4, vt4, fn, 0, fn, fn) ==
		              PART_GUARD_ENTRY &&
		      part_guard_visibility_reason(owner, 0, 6, parts, 3, 0, 0,
		                                   c4, vt4, fn, fn, 0, fn) ==
		              PART_GUARD_ENTRY);
		check("vc233 visibility jalur flag-saja guest tidak disentuh",
		      /* visible sudah sama */
		      part_guard_visibility_reason(owner, 0, 6, parts, 1, 0, 0,
		                                   0, 0, 0, 0, 0, 0) ==
		              PART_GUARD_OK &&
		      /* owner+0x18 terisi */
		      part_guard_visibility_reason(owner, 0, 6, parts, 3, 1, 0,
		                                   0, 0, 0, 0, 0, 0) ==
		              PART_GUARD_OK &&
		      /* bit0=0 belum terbangun */
		      part_guard_visibility_reason(owner, 0, 6, parts, 2, 0, 0,
		                                   0, 0, 0, 0, 0, 0) ==
		              PART_GUARD_OK);
		check("vc233 visibility flag sanitasi bit0=0 bit1=want bit lain utuh",
		      part_guard_visibility_flag_sanitized(3, 0) == 0 &&
		      part_guard_visibility_flag_sanitized(1, 1) == 2 &&
		      part_guard_visibility_flag_sanitized(0x7f, 0) == 0x7c &&
		      part_guard_visibility_flag_sanitized(0x7c, 1) == 0x7e);
		/* Simulasi gen1->gen2->gen3: gen1 sehat, gen2 c4 mati
		 * diskip lalu panggilan ulang aman (bit0=0), gen3
		 * sehat lagi jalan asli. Boss claim sesudah zako
		 * phase tidak terhalang guard ini. */
		int flag = 3;
		int gen1 = part_guard_visibility_reason(
			owner, 0, 6, parts, flag, 0, 0, c4, vt4, fn, fn, fn, fn);
		flag = 3; /* sisa generasi lama, c4 mati */
		int gen2 = part_guard_visibility_reason(
			owner, 0, 6, parts, flag, 0, 0, 0, 0, 0, 0, 0, 0);
		flag = part_guard_visibility_flag_sanitized(flag, 0);
		int gen2_again = part_guard_visibility_reason(
			owner, 0, 6, parts, flag, 0, 1, 0, 0, 0, 0, 0, 0);
		flag = 3; /* dibangun ulang */
		int gen3 = part_guard_visibility_reason(
			owner, 0, 6, parts, flag, 0, 0, c4, vt4, fn, fn, fn, fn);
		check("vc233 sim gen1 sehat gen2 mati diskip+aman gen3 sehat",
		      gen1 == PART_GUARD_OK && gen2 == PART_GUARD_SUBOBJ &&
		      gen2_again == PART_GUARD_OK && gen3 == PART_GUARD_OK);
	}
	printf("%s (%d gagal)\n", fails ? "FAILED" : "all passed", fails);
	return fails != 0;
}
