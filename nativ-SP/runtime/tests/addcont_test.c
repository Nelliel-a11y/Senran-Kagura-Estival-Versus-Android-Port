/* addcont_test.c -- which add-ons a game has (DLC-01, runtime/core/addcont.h): the ones the player added, whose folders
 * are in <RECOMP_FS>/addcont0/, no others.
 *
 * The contract: an add-on is installed when <fs>/addcont0/<name> is a folder; a name is 1..16 letters, digits or '_'
 * (anything else -- empty, too long, a path, "..": not installed, nothing outside addcont0 is looked at); a guest path
 * "addcont0:<name>/<file>" (any case of the device) is under an installed add-on when <name> is.
 * Fail-before: before DLC-01 sceAppUtilDrmOpen licensed every add-on a game asked for and addcont.h did not exist (does
 * not compile).
 *
 * Run (WSL, from this folder):
 *   cc -O1 -g -Wall -I ../core addcont_test.c -o /tmp/addcont_test && /tmp/addcont_test
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "addcont.h"

static int fails, checks;
static void check(const char *what, int ok) { checks++; printf("%-72s %s\n", what, ok ? "ok" : "FAILED"); if (!ok) fails++; }
static int inst(const char *root, const char *id) { return addcont_installed(root, id, strlen(id)); }

int main(void) {
	char root[] = "/tmp/addcont_testXXXXXX";
	if (!mkdtemp(root)) { perror("mkdtemp"); return 2; }
	char p[512];
	snprintf(p, sizeof p, "%s/addcont0", root); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/addcont0/KZBOTZONE0000001", root); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/addcont0/UNIT13ONLINEPASS", root); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/addcont0/AFILE", root); fclose(fopen(p, "w"));   /* a file, not an add-on's folder */
	snprintf(p, sizeof p, "%s/outside", root); mkdir(p, 0755);

	check("an added add-on (its folder in addcont0) is installed", inst(root, "KZBOTZONE0000001"));
	check("another added one too", inst(root, "UNIT13ONLINEPASS"));
	check("one not added is not installed", !inst(root, "KZMAPPACK0000002"));
	check("a file of that name is not an add-on", !inst(root, "AFILE"));
	check("an empty name is not installed", !inst(root, ""));
	check("a 17-character name is not a name", !inst(root, "KZBOTZONE00000011"));
	check("a path out of addcont0 (..) is refused", !inst(root, ".."));
	check("a name with a slash is refused", !inst(root, "../outside"));
	check("only the first n characters count (the 17-byte id's)", addcont_installed(root, "KZBOTZONE0000001XYZ", 16));
	check("no addcont0 at all: nothing is installed", !inst("/nonexistent-root-for-addcont-test", "KZBOTZONE0000001"));

	check("addcont0:UNIT13ONLINEPASS/unlock.dat lies in an installed add-on", addcont_path_installed(root, "addcont0:UNIT13ONLINEPASS/unlock.dat"));
	check("ADDCONT0:/UNIT13ONLINEPASS/unlock.dat too (device case, leading slash)", addcont_path_installed(root, "ADDCONT0:/UNIT13ONLINEPASS/unlock.dat"));
	check("addcont0:OTHERPASS/unlock.dat does not", !addcont_path_installed(root, "addcont0:OTHERPASS/unlock.dat"));
	check("app0:UNIT13ONLINEPASS/unlock.dat is not an add-on path", !addcont_path_installed(root, "app0:UNIT13ONLINEPASS/unlock.dat"));
	check("addcont0:../outside/x is refused", !addcont_path_installed(root, "addcont0:../outside/x"));

	/* v131 (Senran log importer128: hundreds of DLC folders listed in the launcher, game saw only the
	 * 4 PKG-imported ones, every EVD* poll "not installed"): the console fs ignores case, so a folder
	 * whose name differs only in case from the id the game asks for is installed, and the matched
	 * folder name is reported for the log. A turned-off ".off-<id>" folder stays hidden. */
	snprintf(p, sizeof p, "%s/addcont0/evdaar0000000001", root); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/addcont0/.off-EVDAAR0000000002", root); mkdir(p, 0755);
	char matched[32] = "";
	check("lowercase folder answers the uppercase id the game polls (v131)",
	      addcont_installed_as(root, "EVDAAR0000000001", 16, matched, sizeof matched)
	      && !strcmp(matched, "evdaar0000000001"));
	check("exact folder still matches exactly, name reported",
	      addcont_installed_as(root, "KZBOTZONE0000001", 16, matched, sizeof matched)
	      && !strcmp(matched, "KZBOTZONE0000001"));
	check("a turned-off .off-<id> folder is not installed (v131)", !inst(root, "EVDAAR0000000002"));
	check("case-insensitive path check too", addcont_path_installed(root, "addcont0:EVDAAR0000000001/data/x.cpk"));

	/* v131 startup summary: update layer + DLC names + chunks, into the session log */
	snprintf(p, sizeof p, "%s/repatch/00-update/tpk", root);
	{ char q[1024]; snprintf(q, sizeof q, "%s/repatch", root); mkdir(q, 0755);
	  snprintf(q, sizeof q, "%s/repatch/00-update", root); mkdir(q, 0755); mkdir(p, 0755);
	  snprintf(q, sizeof q, "%s/repatch/00-update/tpk/Chunk06.tpk", root); fclose(fopen(q, "w"));
	  snprintf(q, sizeof q, "%s/app0/tpk", root);
	  char a[512]; snprintf(a, sizeof a, "%s/app0", root); mkdir(a, 0755); mkdir(q, 0755);
	  snprintf(q, sizeof q, "%s/app0/tpk/Chunk00.tpk", root); fclose(fopen(q, "w")); }
	FILE *sum = tmpfile();
	check("summary writes to a stream", sum != 0);
	if (sum) {
		addcont_summary(root, sum);
		fflush(sum); rewind(sum);
		static char text[8192]; const size_t got = fread(text, 1, sizeof text - 1, sum); text[got] = 0;
		check("summary: update layer present + on + its chunk",
		      strstr(text, "update layer PRESENT ON") && strstr(text, "Chunk06.tpk"));
		check("summary: base chunk listed", !!strstr(text, "base app0 chunks 1: Chunk00.tpk"));
		check("summary: dlc counts on/off", !!strstr(text, "dlc on=3 off=1"));
		check("summary: dlc names listed (incl. lowercase folder)",
		      strstr(text, "evdaar0000000001") && strstr(text, "KZBOTZONE0000001"));
		check("summary: off name listed without .off- prefix", !!strstr(text, "EVDAAR0000000002"));
		fclose(sum);
	}
	{ FILE *none = tmpfile();
	  if (none) { addcont_summary("/nonexistent-root-for-addcont-test", none); fflush(none); rewind(none);
		static char text[2048]; const size_t got = fread(text, 1, sizeof text - 1, none); text[got] = 0;
		check("summary: absent update + absent addcont0 said plainly",
		      strstr(text, "update layer ABSENT") && strstr(text, "addcont0 ABSENT"));
		fclose(none); } }

	/* v168 rollback: no EVD alias / DLC registration. Even with update
	 * ON + patch data + CA/CD/CH licence folders, an EVD id with no
	 * folder of its own is NOT installed; real licence folders are. */
	{
		char r2[] = "/tmp/addcont_evdXXXXXX";
		check("evd fixture root", mkdtemp(r2) != 0);
		char q[1024];
		const char *dirs[] = {"addcont0", "addcont0/CA0001AX00000000",
			"addcont0/CD0001SISTER0000", "addcont0/CH0001TOPEND0000",
			"repatch", "repatch/00-update", "repatch/00-update/Fnames",
			"repatch/00-update/tpk"};
		for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) {
			snprintf(q, sizeof q, "%s/%s", r2, dirs[i]); mkdir(q, 0755);
		}
		snprintf(q, sizeof q, "%s/repatch/00-update/Fnames/filename.bin", r2);
		{ FILE *f = fopen(q, "w"); fputs("12345678", f); fclose(f); }
		snprintf(q, sizeof q, "%s/repatch/00-update/tpk/Chunk22.tpk", r2);
		{ FILE *f = fopen(q, "w"); fputs("data", f); fclose(f); }
		check("v168 EVD id NOT installed (no alias, update ON + licence)",
		      !inst(r2, "EVDCST0000000000") && !inst(r2, "EVDXHR0000000063"));
		check("v168 EVD path NOT installed",
		      !addcont_path_installed(r2, "addcont0:EVDCST0000000001/data.bin"));
		check("v168 real licence folders still installed",
		      inst(r2, "CA0001AX00000000") && inst(r2, "CD0001SISTER0000"));
		snprintf(q, sizeof q, "rm -rf '%s'", r2); if (system(q)) {}
	}

	snprintf(p, sizeof p, "rm -rf '%s'", root); if (system(p)) {}
	printf(fails ? "%d of %d checks FAILED\n" : "%d checks, all passed\n", fails ? fails : checks, checks);
	return fails != 0;
}
