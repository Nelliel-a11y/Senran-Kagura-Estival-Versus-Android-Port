/* Senran DLC tahap C (v194, diperluas aksesori 2026-12-21):
 * flag unlock runtime-only.
 *
 * fn_8107de10 (base v1.00) adalah penulis flag unlock guest:
 * loop pertama mengosongkan range flag owned DLC (tabel
 * 0x8140e148: 28-34, 506-541, 562-591, 1041-1065, 1592-1605,
 * 1624-1635, 1642-1655, 1666-1675, 1678-1695, 1704-1715,
 * 1724-1735, 1746-1765), loop kedua set/clear flag per entri
 * tabel 0x8140e1ac (4 entri base: lisensi 1216-1219 ->
 * owned 522-525). Alamat flag terdecode dari recomp
 * game_part2.c:
 *   word = 0x81933e90 + 0x5e000 + 0x6ac + (id >> 5) * 4
 *        = 0x8199253c + (id >> 5) * 4, bit = 1u << (id & 31)
 * Hook pack menjalankan fn asli dulu, lalu (toggle DLC sama
 * dengan tahap A/B ON saja) menyetel flag di bawah. Save/shop
 * tidak disentuh; flag hidup di RAM guest saja, jadi toggle
 * OFF fresh / restart = base persis.
 *
 * Enumerasi guest fn_8117191a (decode 2026-12-21): daftar
 * kostum master0-173 digerbang flag available 70+master,
 * owned 418+master field item; rambut hr digerbang
 * available 766+hr / owned 966+hr (tabel hr + 33-46 +
 * 75-99); aksesori idx0-199 (tabel range 0x814122bc
 * head0-39/face40-69/body70-88/arm90-109/leg110-129/
 * richhead138-149/richbody150-169/ext170-199, type
 * 7/8/9/10/11/7/9/13) digerbang available 1166+idx,
 * owned 1566+idx, nama teks 573+idx, shop 394+idx.
 * Pasangan yang sama di tabel kategori shop 0x8140da1c
 * (11 kategori) dan penulis base fn_8107e8fe (avail+owned
 * item base) + loader shop fn_81079f64 (shop.bin byte4 ->
 * available, byte5 -> owned per kategori).
 *
 * ID yang disetel (194 = 97 owned + 97 available):
 * - FreeCos70-72,74-79,94-98 + hr85-94 (48, v194).
 * - FreeCos14-29,34 (34): master88-103,108 rec patch
 *   nonzero, nama ada, CAT patch mengisi descriptor base
 *   size0, owned506-521,526 di dalam range clear EVD
 *   506-541; avail158-173,178.
 * - Aksesori 56 item (112): idx 6,8,31-34,45,46,48,
 *   58-60,72,73,75-77,90,95,100,110,111,138-144,155,156,
 *   158-182. Bukti per item: terkunci di base (bukan
 *   fn_8107e8fe, shop byte4=0), nama patch bukan NU, CAT
 *   ada (base present atau patch mengisi descriptor base
 *   size0), dan salah satu: owned di range clear EVD
 *   fn_8107de10 (31-34,58-60,76,77,100,138-144,158-182)
 *   atau judul lisensi CA/CHEX/CR cocok nama item
 *   (6,8,45,46,48,72,73,75,90,95,110,111,155,156,
 *   170-179). avail1166+idx, owned1566+idx.
 * Ditahan eksplisit (tidak pernah disetel tahap C):
 * FreeCos73,80-93 (master {0,0}), master104-107
 * (avail174-177/owned522-525, jalur lisensi base),
 * hr87-89 nama NU (flag lama tetap, tidak tampil bernama),
 * Swim/Bura (style0-5/0-4 enumerasi per karakter, flag
 * kategori shop1 avail1966/owned2206 disetel base
 * fn_8107e8fe tanpa syarat; varian pl20-24 = CAT tahap A,
 * bukan flag), canbadge00-37 (tidak ada loop enumerasi
 * base: accoffset200-237 + nama teks2061-2098 di luar
 * daftar idx0-199 fn_8117191a, flag tidak terbukti),
 * aksesori idx16,17,19,26,27,28,30 (CAT base dummy
 * identik 40064B, patch di atas slot present tetap
 * asset-base), idx7,9,18,23-25,47,49,91-94,99 (terkunci
 * bernama tapi bukti DLC tidak cukup: bukan range clear
 * EVD, judul lisensi tidak cocok persis). */
#pragma once
#include <stdint.h>

#define SENRAN_DLC_STAGEC_FLAG_BASE 0x8199253cu

static const int senran_dlc_stagec_ids[] = {
	158, 159, 160, 161, 162, 163, 164, 165, /* avail FreeCos14-21 */
	166, 167, 168, 169, 170, 171, 172, 173, /* avail FreeCos22-29 */
	178,                                    /* avail FreeCos34 */
	214, 215, 216,             /* available FreeCos70-72 */
	218, 219, 220, 221, 222, 223, /* available FreeCos74-79 */
	238, 239, 240, 241, 242,   /* available FreeCos94-98 */
	851, 852, 853, 854, 855,   /* available hr85-89 */
	856, 857, 858, 859, 860,   /* available hr90-94 */
	1172, 1174,                /* avail acc6,8 */
	1197, 1198, 1199, 1200,    /* avail acc31-34 */
	1211, 1212, 1214,          /* avail acc45,46,48 */
	1224, 1225, 1226,          /* avail acc58-60 */
	1238, 1239, 1241, 1242, 1243, /* avail acc72,73,75-77 */
	1256, 1261, 1266,          /* avail acc90,95,100 */
	1276, 1277,                /* avail acc110,111 */
	1304, 1305, 1306, 1307, 1308, 1309, 1310, /* avail acc138-144 */
	1321, 1322,                /* avail acc155,156 */
	1324, 1325, 1326, 1327, 1328, 1329, 1330, 1331, /* avail acc158-165 */
	1332, 1333, 1334, 1335, 1336, 1337, 1338, 1339, /* avail acc166-173 */
	1340, 1341, 1342, 1343, 1344, 1345, 1346, 1347, 1348, /* avail acc174-182 */
	506, 507, 508, 509, 510, 511, 512, 513, /* owned FreeCos14-21 */
	514, 515, 516, 517, 518, 519, 520, 521, /* owned FreeCos22-29 */
	526,                                    /* owned FreeCos34 */
	562, 563, 564,             /* owned FreeCos70-72 */
	566, 567, 568, 569, 570, 571, /* owned FreeCos74-79 (73 ditahan) */
	586, 587, 588, 589, 590,   /* owned FreeCos94-98 */
	1051, 1052, 1053, 1054, 1055, /* owned hr85-89 */
	1056, 1057, 1058, 1059, 1060, /* owned hr90-94 */
	1572, 1574,                /* owned acc6,8 */
	1597, 1598, 1599, 1600,    /* owned acc31-34 */
	1611, 1612, 1614,          /* owned acc45,46,48 */
	1624, 1625, 1626,          /* owned acc58-60 */
	1638, 1639, 1641, 1642, 1643, /* owned acc72,73,75-77 */
	1656, 1661, 1666,          /* owned acc90,95,100 */
	1676, 1677,                /* owned acc110,111 */
	1704, 1705, 1706, 1707, 1708, 1709, 1710, /* owned acc138-144 */
	1721, 1722,                /* owned acc155,156 */
	1724, 1725, 1726, 1727, 1728, 1729, 1730, 1731, /* owned acc158-165 */
	1732, 1733, 1734, 1735, 1736, 1737, 1738, 1739, /* owned acc166-173 */
	1740, 1741, 1742, 1743, 1744, 1745, 1746, 1747, 1748, /* owned acc174-182 */
};
#define SENRAN_DLC_STAGEC_N \
	((int)(sizeof senran_dlc_stagec_ids / sizeof *senran_dlc_stagec_ids))

static inline uint32_t senran_dlc_stagec_flag_addr(int id) {
	return SENRAN_DLC_STAGEC_FLAG_BASE + (uint32_t)(id >> 5) * 4u;
}
static inline uint32_t senran_dlc_stagec_flag_bit(int id) {
	return 1u << (id & 31);
}
static inline int senran_dlc_stagec_id_allowed(int id) {
	for (int i = 0; i < SENRAN_DLC_STAGEC_N; i++)
		if (senran_dlc_stagec_ids[i] == id) return 1;
	return 0;
}
