/* v185 hierarki MODS: cermin tabel ModStoreTest.java. */
#include "mods_classify.h"
#include <cstdio>
static int fails, checks;
static void check(const char *name, bool ok) {
	checks++;
	if (!ok) { fails++; printf("FAIL %s\n", name); }
	else printf("ok   %s\n", name);
}
int main() {
	auto miyabi = mods_classify({"Model/Playable/pl01_00/pl01_00_H.cat",
		"Model/Costume/Ninja/01_00_H.cat",
		"Model/Costume/FreeCos/25_00_H.cat", "Ui/act_pl10_tex.cat"},
		-2, false, false);
	check("Miyabi -> Karakter/Ikaruga",
	      miyabi.group == MODS_GROUP_KARAKTER && miyabi.primary == 1);
	check("runtime universal -> Umum",
	      mods_classify({"mod.json"}, -2, true, false).group == MODS_GROUP_UMUM);
	auto sweater = mods_classify({"Model/Costume/Uniform/07_00_H.cat"},
	                             7, false, false);
	check("sweater Hikage -> Kostum label Hikage",
	      sweater.group == MODS_GROUP_KOSTUM && sweater.primary == 7);
	check("FreeCos -> Kostum",
	      mods_classify({"Model/Costume/FreeCos/25_00_H.cat"},
	                    -2, false, false).group == MODS_GROUP_KOSTUM);
	check("pack kostum multi -> Kostum",
	      mods_classify({"Model/Costume/Ninja/01_00_H.cat",
	                     "Model/Costume/Ninja/02_00_H.cat"},
	                    -2, false, false).group == MODS_GROUP_KOSTUM);
	check("Gintoki pl12 -> Karakter/Yozakura",
	      mods_classify({"Model/Playable/pl12_00/a.cat"},
	                    -2, false, false).primary == 12);
	check("dua karakter utama terbanyak",
	      mods_classify({"Model/Playable/pl01_00/a.cat",
	                     "Model/Playable/pl01_00/b.cat",
	                     "Model/Playable/pl10_00/a.cat"},
	                    -2, false, false).primary == 1);
	check(">=6 karakter -> Umum",
	      mods_classify({"Model/Playable/pl00_00/a.cat",
	                     "Model/Playable/pl01_00/a.cat",
	                     "Model/Playable/pl02_00/a.cat",
	                     "Model/Playable/pl03_00/a.cat",
	                     "Model/Playable/pl04_00/a.cat",
	                     "Model/Playable/pl05_00/a.cat"},
	                    -2, false, false).group == MODS_GROUP_UMUM);
	check("Ui/Text -> Umum",
	      mods_classify({"Ui/Text/text.cat", "Movie/op.pmf"},
	                    -2, false, false).group == MODS_GROUP_UMUM);
	check("portrait/field/unknown -> Lainnya",
	      mods_classify({"Ui/act_pl01_tex.cat"}, -2, false, false).group
	              == MODS_GROUP_LAINNYA
	      && mods_classify({"Model/Field/bg10.cat"}, -2, false, false).group
	              == MODS_GROUP_LAINNYA
	      && mods_classify({"data/x.cpk"}, -2, false, false).group
	              == MODS_GROUP_LAINNYA);
	check("context body -> Karakter",
	      mods_classify({"Model/Costume/Uniform/18_00_H.cat",
	                     "Model/Playable/pl18_00/a.cat"},
	                    18, false, true).group == MODS_GROUP_KARAKTER);
	printf("mods_classify: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
