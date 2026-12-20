/* v175 host test: session scope + snapshot-match gate. Repatch
 * serves 005 only while freebattle.json matches the Mulai snapshot;
 * panel changes mid-battle serve original, never mix sessions.
 * Build: cc -O1 -g -Wall -Wextra -I ../core freebattle_audit_test.c -lpthread
 * It does not run the guest; it proves the decisions the patched code makes. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
/* repatch.h body-option settings stubs (settings.c in the runtime) */
int settings_int(const char *key, int def) { (void)key; return def; }
unsigned settings_gen(void) { return 1; }
#include "repatch.h"

static int fails;
static void check(const char *what, int ok) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) fails++;
}
static void write_json(const char *root, int player, int enemy, int stage) {
	char path[512];
	snprintf(path, sizeof path, "%s/repatch/005-freebattle/freebattle.json", root);
	FILE *f = fopen(path, "wb");
	assert(f);
	fprintf(f, "{\"player\":%d,\"enemy\":%d,\"stage\":%d,\"mission\":25}\n",
	        player, enemy, stage);
	fclose(f);
}

int main(void) {
	char root[] = "/tmp/fb-audit-XXXXXX";
	assert(mkdtemp(root));
	char path[512];
	snprintf(path, sizeof path, "%s/repatch", root); assert(mkdir(path, 0700) == 0);
	snprintf(path, sizeof path, "%s/repatch/005-freebattle", root);
	assert(mkdir(path, 0700) == 0);

	fb_session_test_reset();
	write_json(root, 1, 19, 23);
	check("Terapkan tanpa Mulai: overlay tidak serve",
	      !fb_session_active());
	check("Terapkan tanpa Mulai: full-max/practice mati",
	      !fb_session_hpsp_full() && !fb_session_practice());
	check("descriptor manual dibiarkan original",
	      fb_session_descriptor_claim(0x23) == FB_DESCRIPTOR_ALLOW);
	check("exit redirect manual tidak aktif",
	      fb_session_exit_redirect(11, 15) == -1);

	check("begin invalid level ditolak",
	      fb_session_begin(1, 19, 23, 3, 1, 1, 0) == 0 && !fb_session_active());
	check("begin invalid ai ditolak",
	      fb_session_begin(1, 19, 23, 2, 1, 1, 5) == 0 && !fb_session_active());
	const int gen1 = fb_session_begin(1, 19, 23, 2, 1, 1, 0);
	check("Mulai generation 1 aktif", gen1 == 1 && fb_session_active());
	check("session aktif: overlay serve snapshot cocok",
	      repatch_fb_snapshot_matches(root));
	write_json(root, 5, 15, 12); /* Terapkan baru di tengah battle */
	check("panel tengah battle: mismatch tidak serve pilihan baru",
	      fb_session_active() && !repatch_fb_snapshot_matches(root));
	check("snapshot hook tetap pilihan Mulai",
	      fb_session_player() == 1 && fb_session_enemy() == 19 &&
	      fb_session_stage() == 23 && fb_session_level_max() == 2);
	write_json(root, 1, 19, 23);
	check("json kembali snapshot: serve lagi", repatch_fb_snapshot_matches(root));
	check("zako disuppress hanya sesi", 
	      fb_session_descriptor_claim(0x23) == FB_DESCRIPTOR_SUPPRESS_ZAKO);
	check("enemy pertama claim", 
	      fb_session_descriptor_claim(19) == FB_DESCRIPTOR_ENEMY);
	check("extra cast disuppress", 
	      fb_session_descriptor_claim(5) == FB_DESCRIPTOR_SUPPRESS_EXTRA);
	fb_session_descriptor_reset("test retry SetData(1,25)");
	check("retry: enemy claim reset, tidak disuppress",
	      fb_session_descriptor_claim(19) == FB_DESCRIPTOR_ENEMY);
	check("belum seen battle: exit tidak redirect",
	      fb_session_exit_redirect(11, 15) == -1);
	check("scene battle tidak end", !fb_session_scene_should_end(11, -1));
	check("win/lose battle->mission-select redirect Dojo",
	      fb_session_exit_redirect(11, 15) == FB_SESSION_SCENE_DOJO);
	check("keluar battle harus end", fb_session_scene_should_end(12, -1));

	check("end generation 1", fb_session_end("test exit") == 1);
	check("setelah exit snapshot bersih",
	      !fb_session_active() && fb_session_player() == -1 &&
	      fb_session_enemy() == -1 && fb_session_stage() == -1 &&
	      fb_session_level_max() == 0 && !fb_session_hpsp_full() &&
	      !fb_session_practice());
	check("setelah exit overlay/manual original",
	      !fb_session_active() &&
	      fb_session_descriptor_claim(0x23) == FB_DESCRIPTOR_ALLOW &&
	      fb_session_exit_redirect(11, 15) == -1);

	write_json(root, 5, 15, 12);
	const int gen2 = fb_session_begin(5, 15, 12, 1, 0, 1, 4);
	check("second Mulai generation 2 + pilihan Terapkan baru",
	      gen2 == 2 && fb_session_active());
	check("second run enemy claim fresh",
	      fb_session_descriptor_claim(15) == FB_DESCRIPTOR_ENEMY);
	check("second run end", fb_session_end("test second exit") == 2);

	/* Reopen/process baru dimodelkan reset host: tidak ada sesi warisan. */
	fb_session_test_reset();
	check("reopen tidak mewarisi sesi",
	      !fb_session_active() && !fb_session_active());

	printf(fails ? "RESULT FAIL %d\n" : "RESULT PASS\n", fails);
	return fails != 0;
}
