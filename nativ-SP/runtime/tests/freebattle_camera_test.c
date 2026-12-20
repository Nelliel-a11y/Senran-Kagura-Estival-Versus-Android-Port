/* v174 reproduksi lokal crash Free Battle gen2 log HP v173.
 *
 * Batas jujur: ini host/state-machine + log-oracle, BUKAN guest
 * battle asli (panel headless tidak bisa diklik, guest Linux
 * basi). Yang dibuktikan: (1) fakta log v173 persis seperti
 * diklaim (bila path session.log diberikan argv[1]), (2) model
 * fn_81085a5c: global kamera basi blok Dojo terhapus -> jalur
 * STALE/call-to-0, sesudah clear saat Mulai -> jalur null bawaan
 * game, sesudah setter battle -> CALL sehat, (3) urutan session
 * gen1 pause-abort/menang -> Nirkabel asli tanpa panel -> gen2
 * stok -> gen3 Sayuri dua arah dengan clear tiap Mulai,
 * (4) AI lima mode + level Keduanya indeks49/display50 tidak
 * berubah, (5) alasan gate brain persis untuk near-miss Sayuri.
 *
 * Build: cc -O1 -g -Wall -I ../core freebattle_camera_test.c -lpthread
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freebattle_session.h"
#include "senran_camera.h"
#include "senran_cheats.h"

static int checks, failures;
#define CHECK(cond, msg) do { checks++; if (!(cond)) { \
	failures++; fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, msg); \
} } while (0)

/* --- log-oracle v173: fakta yang harus ada / tidak ada --- */
static char *read_all(const char *path) {
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	char *buf = malloc((size_t)n + 1);
	if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
		fclose(f); free(buf); return NULL;
	}
	buf[n] = 0;
	fclose(f);
	return buf;
}
static int count_sub(const char *hay, const char *needle) {
	int n = 0;
	const char *p = hay;
	while ((p = strstr(p, needle)) != NULL) { n++; p += strlen(needle); }
	return n;
}
static void log_oracle(const char *path) {
	char *log = read_all(path);
	CHECK(log != NULL, "session.log terbaca");
	if (!log) return;
	CHECK(strstr(log, "build: importer173 vc175") != NULL, "stamp v173");
	/* gen1 Jasmine/pl20 vs Sayuri/pl27 bg10 Pasif masuk */
	CHECK(strstr(log, "START generation=1 player=pl20 enemy=pl27 "
	                  "stage=bg10") != NULL, "gen1 pl20 vs pl27 bg10");
	CHECK(strstr(log, "practice=1 ai=1") != NULL, "gen1 Practice Pasif");
	CHECK(strstr(log, "boss descriptor param=27 ai=Pasif(1) "
	                  "level 0 -> 49 generation=1") != NULL,
	      "gen1 Sayuri descriptor level indeks49");
	CHECK(strstr(log, "enemy cast identified") != NULL &&
	      strstr(log, "param=27 generation=1") != NULL,
	      "gen1 enemy cast Sayuri teridentifikasi");
	/* brain Pasif TIDAK terpicu gen1: nol log scaling brain */
	CHECK(count_sub(log, "practice ai: brain Pasif wait") == 0,
	      "gen1 nol brain Pasif wait (near-miss belum ada di v173)");
	CHECK(count_sub(log, "practice ai: brain") == 0,
	      "nol log brain sama sekali di v173");
	/* exit gen1 scene11->12 Nirkabel asli, registry cleared */
	CHECK(strstr(log, "scene: current 11->12") != NULL, "exit 11->12");
	CHECK(strstr(log, "registry cleared n=5") != NULL, "registry cleared");
	/* gen2 Murakumo/pl11 vs Sayuri crash pre-cast */
	CHECK(strstr(log, "START generation=2 player=pl11 enemy=pl27 "
	                  "stage=bg10") != NULL, "gen2 pl11 vs pl27 bg10");
	CHECK(strstr(log, "dbgalloc: begin Mulai") != NULL &&
	      strstr(log, "used=1721 capacity=8192") != NULL,
	      "dbgalloc gen2 tidak penuh 1721/8192");
	CHECK(count_sub(log, "part-guard: skip") == 0,
	      "nol part-guard skip (bukan akar part)");
	const char *crash = strstr(log, "call to 0");
	CHECK(crash != NULL && strstr(crash, "lr 0x81085a9f") != NULL,
	      "crash call-to-0 lr81085a9f");
	/* crash sesudah file act tex terakhir, sebelum cast gen2 */
	const char *tex = strstr(log, "Ui/act_pl05_tex.cat");
	CHECK(tex && crash && tex < crash, "file terakhir act tex sebelum crash");
	CHECK(strstr(log, "cast-init") != NULL &&
	      count_sub(log, "generation=2") > 0 &&
	      strstr(crash, "cast-init") == NULL,
	      "tidak ada cast-init sesudah crash gen2");
	/* gen2 Dojo task di blok yang sama dengan objek kamera basi */
	CHECK(strstr(log, "generation=2 Dojo task=0x27400010") != NULL,
	      "Dojo task gen2 0x27400010");
	free(log);
	printf("log-oracle v173: ok\n");
}

/* --- model guest kamera fn_81085a5c + setter fn_81085f68 --- */
typedef struct { uint32_t global; } GuestCam;
static int cam_update_path(const GuestCam *g, uint32_t vt,
                           uint32_t e1c, uint32_t e24) {
	return senran_camera_update_path(g->global, vt, e1c, e24);
}
static void cam_mulai_clear(GuestCam *g) {   /* fix v174 hooks.c */
	if (senran_camera_should_clear(g->global)) g->global = 0;
}
static void cam_setter(GuestCam *g, uint32_t obj) { g->global = obj; }

/* Satu run Free Battle di state-machine session + kamera guest.
 * stale_obj = isi global sebelum Mulai (0 = bersih); with_fix =
 * clear v174 saat Mulai. Return jalur kamera saat load battle
 * sebelum setter battle, lalu setter memasang kamera sehat. */
static int run_battle(GuestCam *g, int player, int enemy, int ai,
                      int with_fix, int exit_next) {
	const int gen = fb_session_begin(player, enemy, 10,
	                                 SENRAN_FB_LEVEL_BOTH, 0, 1, ai);
	CHECK(gen > 0, "session begin");
	CHECK(fb_session_player() == player && fb_session_enemy() == enemy,
	      "snapshot pemain/musuh");
	CHECK(fb_session_level_max() == SENRAN_FB_LEVEL_BOTH,
	      "level Keduanya");
	if (with_fix) cam_mulai_clear(g);
	/* scene12 -> 11, load: update kamera jalan sebelum setter */
	CHECK(fb_session_scene_should_end(12, 11) == 0, "start tidak end");
	const int path = cam_update_path(g, 0, 0, 0); /* wilayah ter-zero */
	CHECK(fb_session_scene_should_end(11, -1) == 0, "battle current");
	/* setter battle memasang kamera sehat */
	cam_setter(g, 0x2c900100u);
	CHECK(cam_update_path(g, 0x813f0000u, 0x81086001u, 0x81086011u) ==
	      SENRAN_CAMERA_PATH_CALL, "kamera battle sehat CALL");
	/* exit menang/kalah/pause-abort: redirect Nirkabel asli,
	 * panel tidak pernah auto-open */
	CHECK(fb_session_exit_redirect(11, exit_next) ==
	      FB_SESSION_SCENE_DOJO, "exit redirect scene12 Nirkabel asli");
	CHECK(fb_session_return_take(12, -1) == 0, "panel tidak auto-open");
	fb_session_end("test exit Nirkabel asli");
	CHECK(!fb_session_active(), "session berakhir");
	/* Dojo baru memakai blok lama; global masih menunjuk kamera
	 * battle run ini yang akan terhapus bersama scene/Dojo */
	g->global = 0x2749ce30u;   /* objek basi di blok Dojo terhapus */
	return path;
}

int main(int argc, char **argv) {
	if (argc > 1) log_oracle(argv[1]);

	/* Reproduksi crash v173 tanpa fix: gen2 global basi,
	 * vtable/entry terbaca 0 dari wilayah ter-zero -> STALE
	 * (blx 0 lr81085a9f persis log). */
	{
		GuestCam g = { 0x2749ce30u };
		CHECK(cam_update_path(&g, 0, 0, 0) == SENRAN_CAMERA_PATH_STALE,
		      "tanpa fix: kamera basi = STALE call-to-0");
		CHECK(SENRAN_CAMERA_GLOBAL == 0x8140e378u, "global kamera");
		CHECK(SENRAN_CAMERA_NULL_PATH == 0x81085f3cu, "jalur null game");
	}

	/* Urutan Nelliel dengan fix: gen1 Jasmine vs Sayuri Pasif,
	 * pause-abort -> Nirkabel -> panel lagi -> gen2 Murakumo vs
	 * Sayuri (rute crash log) -> gen3 stok -> Sayuri pemain ->
	 * Ikaruga vs Sayuri musuh. Clear tiap Mulai -> jalur null
	 * aman sebelum setter, tidak pernah STALE. */
	fb_session_test_reset();
	GuestCam g = { 0x2749ce30u };   /* kamera Dojo hub sebelum gen1 */
	CHECK(run_battle(&g, 20, 27, SENRAN_PRACTICE_PASIF, 1, 15) ==
	      SENRAN_CAMERA_PATH_NULL, "gen1 pl20 vs Sayuri Pasif null-path");
	CHECK(run_battle(&g, 11, 27, SENRAN_PRACTICE_PASIF, 1, 15) ==
	      SENRAN_CAMERA_PATH_NULL, "gen2 pl11 vs Sayuri rute crash aman");
	CHECK(run_battle(&g, 1, 1, SENRAN_PRACTICE_NORMAL, 1, 15) ==
	      SENRAN_CAMERA_PATH_NULL, "gen3 stok Katsuragi vs Katsuragi");
	CHECK(run_battle(&g, 27, 1, SENRAN_PRACTICE_AGRESIF, 1, 15) ==
	      SENRAN_CAMERA_PATH_NULL, "Sayuri pemain vs Ikaruga");
	CHECK(run_battle(&g, 1, 27, SENRAN_PRACTICE_MAKS, 1, 15) ==
	      SENRAN_CAMERA_PATH_NULL, "Ikaruga vs Sayuri musuh");
	CHECK(fb_session_generation() == 5, "generation naik tiap Mulai");
	/* roster: Sayuri ok, DLC/patch pl25/26/28-34 tetap ditolak */
	CHECK(fb_session_char_ok(27) && !fb_session_char_ok(25) &&
	      !fb_session_char_ok(26) && !fb_session_char_ok(28) &&
	      !fb_session_char_ok(34), "roster Sayuri saja, DLC ditahan");

	/* AI lima mode: semantik tidak berubah v174 */
	CHECK(senran_practice_brain_wait_permille(SENRAN_PRACTICE_PASIF) == 3000 &&
	      senran_practice_brain_engage_permille(SENRAN_PRACTICE_PASIF) == 500,
	      "Pasif slow wait x3 engage x0.5");
	CHECK(senran_practice_brain_wait_permille(SENRAN_PRACTICE_NORMAL) == 1000 &&
	      senran_practice_brain_engage_permille(SENRAN_PRACTICE_NORMAL) == 1000,
	      "Normal asli tidak diskala");
	CHECK(senran_practice_brain_wait_permille(SENRAN_PRACTICE_AGRESIF) == 500 &&
	      senran_practice_brain_engage_permille(SENRAN_PRACTICE_AGRESIF) == 1500,
	      "Agresif fast");
	CHECK(senran_practice_brain_wait_permille(SENRAN_PRACTICE_MAKS) == 250 &&
	      senran_practice_brain_engage_permille(SENRAN_PRACTICE_MAKS) == 2000,
	      "Maks fastest");
	/* level: Practice tidak menskala, Keduanya indeks49/display50 */
	for (int ai = 0; ai <= 4; ai++)
		CHECK(senran_practice_enemy_level(ai, 7) == 7,
		      "Practice tidak mengubah level");
	CHECK(SENRAN_LEVEL_MAX_INDEX == 49, "level maks indeks49 display50");

	/* Gate brain: sehat lolos, tiap near-miss Sayuri beralasan */
	CHECK(senran_practice_brain_gate(1, 1, 1, 1, 27, 27, 27, 1, 1) ==
	      SENRAN_BRAIN_GATE_OK, "brain Sayuri sehat lolos gate");
	CHECK(senran_practice_brain_gate(1, 1, 1, 1, 35, 27, 27, 1, 1) ==
	      SENRAN_BRAIN_GATE_PARAM, "near-miss param boss aiNN bukan 27");
	CHECK(senran_practice_brain_gate(1, 1, 1, 1, 27, 27, 5, 1, 1) ==
	      SENRAN_BRAIN_GATE_CAST_PARAM, "near-miss cast-param beda");
	CHECK(senran_practice_brain_gate(1, 1, 1, 1, 27, 27, 27, 0, 1) ==
	      SENRAN_BRAIN_GATE_NO_AIDATA, "near-miss cast aidata null");
	CHECK(senran_practice_brain_gate(1, 1, 1, 1, 27, 27, 27, 1, 0) ==
	      SENRAN_BRAIN_GATE_NO_AIDATA, "near-miss brain aidata null");
	CHECK(senran_practice_brain_gate(1, 1, 1, 2, 27, 27, 27, 1, 1) ==
	      SENRAN_BRAIN_GATE_CAST_TYPE, "near-miss cast type bukan 1");
	CHECK(senran_practice_brain_gate(0, 1, 1, 1, 27, 27, 27, 1, 1) ==
	      SENRAN_BRAIN_GATE_NO_SESSION, "manual mission tidak disentuh");
	CHECK(strcmp(senran_practice_brain_gate_name(
		SENRAN_BRAIN_GATE_PARAM), "brain-param-bukan-musuh") == 0,
	      "nama alasan near-miss untuk log");

	printf("freebattle_camera_test: %d checks, %d failures\n",
	       checks, failures);
	return failures ? 1 : 0;
}
