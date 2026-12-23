/* DLC stage C flag IDs: tepat 194 ID runtime-only (97 available + 97 owned):
 * FreeCos14-29,34,70-72,74-79,94-98 + hr85-94 + aksesori 56 item
 * (avail1166+idx/owned1566+idx, enumerasi fn_8117191a).
 * Held 73/80-93/master104-107/Swim/Bura/canbadge/acc dummy+tak-terbukti
 * tidak disentuh, alamat/bit sesuai decode fn_8107de10. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "dlc_stagec.h"
static int fails;
static void check(const char *name, int ok) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", name); fails += !ok;
}
int main(void) {
	const int want[] = {
	                    158,159,160,161,162,163,164,165,166,167,
	                    168,169,170,171,172,173,178,214,215,216,
	                    218,219,220,221,222,223,238,239,240,241,
	                    242,851,852,853,854,855,856,857,858,859,
	                    860,1172,1174,1197,1198,1199,1200,1211,1212,1214,
	                    1224,1225,1226,1238,1239,1241,1242,1243,1256,1261,
	                    1266,1276,1277,1304,1305,1306,1307,1308,1309,1310,
	                    1321,1322,1324,1325,1326,1327,1328,1329,1330,1331,
	                    1332,1333,1334,1335,1336,1337,1338,1339,1340,1341,
	                    1342,1343,1344,1345,1346,1347,1348,506,507,508,
	                    509,510,511,512,513,514,515,516,517,518,
	                    519,520,521,526,562,563,564,566,567,568,
	                    569,570,571,586,587,588,589,590,1051,1052,
	                    1053,1054,1055,1056,1057,1058,1059,1060,1572,1574,
	                    1597,1598,1599,1600,1611,1612,1614,1624,1625,1626,
	                    1638,1639,1641,1642,1643,1656,1661,1666,1676,1677,
	                    1704,1705,1706,1707,1708,1709,1710,1721,1722,1724,
	                    1725,1726,1727,1728,1729,1730,1731,1732,1733,1734,
	                    1735,1736,1737,1738,1739,1740,1741,1742,1743,1744,
	                    1745,1746,1747,1748,
	                    };
	check("stagec tepat 194 ID persis urutan/range",
	      SENRAN_DLC_STAGEC_N == 194 &&
	      !memcmp(senran_dlc_stagec_ids, want, sizeof want));
	int held = 1;
	const int no[] = {213,217,224,225,226,227,228,229,230,231,232,233,
	                  234,235,236,237,243,850,861,
	                  565,572,573,574,575,576,577,578,579,580,581,
	                  582,583,584,585,591,1050,1061,
	                  174,175,176,177,522,523,524,525,1182,1582,1183,1583,1185,1585,1192,1592,1193,1593,1194,1594,1196,1596,1173,1573,1175,1575,1184,1584,1189,1589,1190,1590,1191,1591,1213,1613,1215,1615,1257,1657,1258,1658,1259,1659,1260,1660,1265,1665,1366,1766,1966,2206,157,179,505,527};
	for (size_t i = 0; i < sizeof no / sizeof *no; i++)
		held &= !senran_dlc_stagec_id_allowed(no[i]);
	check("stagec held 73/80-93/master104-107/acc-dummy/canbadge/Swim tidak allowed", held);
	check("stagec alamat 562 = base+17*4 bit18",
	      senran_dlc_stagec_flag_addr(562) == 0x8199253cu + 17u * 4u &&
	      senran_dlc_stagec_flag_bit(562) == (1u << 18));
	check("stagec alamat 571 bit27, 586 bit10, 590 bit14",
	      senran_dlc_stagec_flag_bit(571) == (1u << 27) &&
	      senran_dlc_stagec_flag_bit(586) == (1u << 10) &&
	      senran_dlc_stagec_flag_bit(590) == (1u << 14) &&
	      senran_dlc_stagec_flag_addr(586) == 0x8199253cu + 18u * 4u);
	check("stagec hr85-94 alamat 1051 bit27 .. 1060 bit4",
	      senran_dlc_stagec_flag_addr(1051) == 0x8199253cu + 32u * 4u &&
	      senran_dlc_stagec_flag_bit(1051) == (1u << 27) &&
	      senran_dlc_stagec_flag_addr(1060) == 0x8199253cu + 33u * 4u &&
	      senran_dlc_stagec_flag_bit(1060) == (1u << 4));
	/* simulasi word guest: set 194 flag, held bit tetap 0 */
	uint32_t words[80] = {0};
	for (int i = 0; i < SENRAN_DLC_STAGEC_N; i++) {
		const int id = senran_dlc_stagec_ids[i];
		words[id >> 5] |= senran_dlc_stagec_flag_bit(id);
	}
	int set = 0;
	for (int i = 0; i < SENRAN_DLC_STAGEC_N; i++) {
		const int id = senran_dlc_stagec_ids[i];
		set += (words[id >> 5] & senran_dlc_stagec_flag_bit(id)) != 0;
	}
	int held_clear = 1;
	for (size_t i = 0; i < sizeof no / sizeof *no; i++)
		held_clear &= !(words[no[i] >> 5] &
		                (1u << (no[i] & 31)));
	check("stagec simulasi 194 set, held tetap 0",
	      set == 194 && held_clear);
	/* Simulasi enumerasi fn_8117191a: master 0-173 terdaftar
	 * hanya bila flag available 70+master set; owned
	 * 418+master hanya field item. Base shop byte4 master
	 * 124-173 nol, jadi available target awalnya kosong.
	 * Sebelum fix (owned saja): target tampil 0. Sesudah
	 * fix (available+owned tahap C): 14 tampil+owned,
	 * held FreeCos73/80-93 tetap 0. Rambut pasangan
	 * available 766+hr / owned 966+hr: 0 -> 10. */
	{
		const int target_slots[] = {70,71,72,74,75,76,77,78,79,
		                            94,95,96,97,98};
		int before = 0, after = 0, after_owned = 0, held_shown = 0;
		for (size_t i = 0; i < sizeof target_slots / sizeof *target_slots; i++) {
			const int master = target_slots[i] + 74;
			const int avail = 70 + master, owned = 418 + master;
			before += 0; /* available base shop byte4 = 0 */
			after += (words[avail >> 5] & (1u << (avail & 31))) != 0;
			after_owned += (words[owned >> 5] & (1u << (owned & 31))) != 0;
		}
		for (int slot = 73; slot <= 93; slot++) {
			if (slot >= 74 && slot <= 79) continue;
			const int avail = 70 + slot + 74;
			held_shown += (words[avail >> 5] & (1u << (avail & 31))) != 0;
		}
		int hair_before = 0, hair_after = 0, hair_owned = 0;
		for (int hr = 85; hr <= 94; hr++) {
			const int avail = 766 + hr, owned = 966 + hr;
			hair_after += (words[avail >> 5] & (1u << (avail & 31))) != 0;
			hair_owned += (words[owned >> 5] & (1u << (owned & 31))) != 0;
		}
		printf("simulasi enumerasi DLC: FreeCos tampil %d->%d owned %d held %d; hr tampil %d->%d owned %d\n",
		       before, after, after_owned, held_shown,
		       hair_before, hair_after, hair_owned);
		check("stagec enumerasi FreeCos 0->14, held 0",
		      before == 0 && after == 14 && after_owned == 14 &&
		      held_shown == 0);
		check("stagec enumerasi hr85-94 0->10",
		      hair_before == 0 && hair_after == 10 && hair_owned == 10);
	}
	/* Simulasi enumerasi aksesori fn_8117191a: idx0-199
	 * tampil hanya bila available 1166+idx set (range tabel
	 * 0x814122bc); 56 item DLC terbukti tampil+owned,
	 * dummy/tak-terbukti tetap 0. FreeCos14-29,34 tampil
	 * via available 70+master. */
	{
		static const int acc_idx[] = {6,8,31,32,33,34,45,46,48,
			58,59,60,72,73,75,76,77,90,95,100,110,111,
			138,139,140,141,142,143,144,155,156,
			158,159,160,161,162,163,164,165,166,167,168,169,
			170,171,172,173,174,175,176,177,178,179,180,181,182};
		int acc_shown = 0, acc_owned = 0, acc_held = 0;
		for (size_t i = 0; i < sizeof acc_idx / sizeof *acc_idx; i++) {
			const int avail = 1166 + acc_idx[i];
			const int owned = 1566 + acc_idx[i];
			acc_shown += (words[avail >> 5] & (1u << (avail & 31))) != 0;
			acc_owned += (words[owned >> 5] & (1u << (owned & 31))) != 0;
		}
		static const int acc_no[] = {7,9,16,17,18,19,23,24,25,26,
			27,28,30,47,49,91,92,93,94,99,183,199};
		for (size_t i = 0; i < sizeof acc_no / sizeof *acc_no; i++) {
			const int avail = 1166 + acc_no[i];
			acc_held += (words[avail >> 5] & (1u << (avail & 31))) != 0;
		}
		int fc14 = 0;
		for (int slot = 14; slot <= 34; slot++) {
			if (slot > 29 && slot < 34) continue;
			const int avail = 70 + slot + 74;
			fc14 += (words[avail >> 5] & (1u << (avail & 31))) != 0;
		}
		printf("simulasi enumerasi aksesori: tampil %d owned %d held %d; FreeCos14-29,34 tampil %d\n",
		       acc_shown, acc_owned, acc_held, fc14);
		check("stagec enumerasi aksesori 56 tampil+owned, held 0",
		      acc_shown == 56 && acc_owned == 56 && acc_held == 0);
		check("stagec enumerasi FreeCos14-29,34 tampil 17", fc14 == 17);
	}
	printf("dlc_stagec_test: %s\n", fails ? "FAIL" : "all checks passed");
	return fails != 0;
}
