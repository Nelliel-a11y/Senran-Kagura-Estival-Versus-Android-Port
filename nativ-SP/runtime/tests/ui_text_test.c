/* ui_text_test.c — U12a: the string catalog, the language decision and the font's glyph range check.
 *
 * Build in WSL (literal flags -- the tool layer eats $VARS):
 *   cc -O1 -g -Wall -I ../ui ui_text_test.c ../ui/ui_text.c -o /tmp/ui_text_test && /tmp/ui_text_test
 */
#include <stdio.h>
#include <string.h>
#include "ui_text.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void) {
	/* the language decision: an explicit preference wins; otherwise the locale's prefix */
	ui_text_lang_load("de", "en-US"); CHECK(!strcmp(ui_text_lang(), "de"));
	ui_text_lang_load("en", "de-DE"); CHECK(!strcmp(ui_text_lang(), "en"));
	ui_text_lang_load("auto", "de-DE"); CHECK(!strcmp(ui_text_lang(), "de"));
	ui_text_lang_load("auto", "de"); CHECK(!strcmp(ui_text_lang(), "de"));
	ui_text_lang_load("auto", "de_AT"); CHECK(!strcmp(ui_text_lang(), "de"));
	ui_text_lang_load("auto", "en-US"); CHECK(!strcmp(ui_text_lang(), "en"));
	ui_text_lang_load("auto", "fr-FR"); CHECK(!strcmp(ui_text_lang(), "en"));
	ui_text_lang_load("auto", NULL); CHECK(!strcmp(ui_text_lang(), "en"));
	ui_text_lang_load(NULL, "de-AT"); CHECK(!strcmp(ui_text_lang(), "de"));
	ui_text_lang_load("bogus", "de"); CHECK(!strcmp(ui_text_lang(), "de"));   /* an unknown preference: the locale */
	ui_text_lang_load("bogus", NULL); CHECK(!strcmp(ui_text_lang(), "en"));
	/* Senran v49: Indonesian explicit, and auto from an id/in locale */
	ui_text_lang_load("id", "en-US"); CHECK(!strcmp(ui_text_lang(), "id"));
	ui_text_lang_load("auto", "id-ID"); CHECK(!strcmp(ui_text_lang(), "id"));
	ui_text_lang_load("auto", "in_ID"); CHECK(!strcmp(ui_text_lang(), "id"));
	ui_text_lang_load("en", "id-ID"); CHECK(!strcmp(ui_text_lang(), "en"));

	/* lookups: English and German; an unknown id shows itself */
	ui_text_lang_load("en", NULL);
	CHECK(!strcmp(ui_tr("nav.help"), "nav.help"));   /* v194: Help tab/string removed */
	CHECK(!strcmp(ui_tr("foot.capture"), "foot.capture"));   /* v194: capture-frame string removed */
	CHECK(!strcmp(ui_tr("foot.save_failed"), "Settings could not be saved"));
	CHECK(!strcmp(ui_tr("nope.not_here"), "nope.not_here"));
	ui_text_lang_load("id", NULL);
	CHECK(!strcmp(ui_tr("nav.game"), "Permainan"));
	CHECK(!strcmp(ui_tr("display.ar_native"), "Asli 16:9"));
	CHECK(!strcmp(ui_tr("nav.controls"), "Kontrol"));
	CHECK(!strcmp(ui_tr("ctrl.osb_macro"), "Tombol macro kustom"));
	CHECK(!strcmp(ui_tr("nope.not_here"), "nope.not_here"));
	ui_text_lang_load("de", NULL);
	CHECK(!strcmp(ui_tr("nav.game"), "Spiel"));
	CHECK(!strcmp(ui_tr("foot.save_failed"), "Einstellungen konnten nicht gespeichert werden"));
	CHECK(!strcmp(ui_tr("nope.not_here"), "nope.not_here"));

	/* v131: Free Battle HP/SP penuh toggle strings */
	ui_text_lang_load("id", NULL);
	CHECK(!strcmp(ui_tr("game.freebattle_hpsp_full"), "HP/SP penuh (pemain)"));
	CHECK(strcmp(ui_tr("game.freebattle_hpsp_full_help"), "game.freebattle_hpsp_full_help"));
	ui_text_lang_load("en", NULL);
	CHECK(!strcmp(ui_tr("game.freebattle_hpsp_full"), "Full HP/SP (player)"));

	/* v132: Free Battle level/stat maks + Practice AI strings */
	ui_text_lang_load("id", NULL);
	CHECK(!strcmp(ui_tr("game.freebattle_level_max"), "Level/stat maks"));
	CHECK(!strcmp(ui_tr("game.freebattle_level_both"), "Keduanya"));
	CHECK(!strcmp(ui_tr("game.freebattle_practice"), "Mode Practice"));
	CHECK(!strcmp(ui_tr("game.freebattle_ai"), "AI musuh"));
	CHECK(!strcmp(ui_tr("game.freebattle_ai_diam"), "Diam"));
	CHECK(!strcmp(ui_tr("game.freebattle_ai_agresif"), "Agresif"));
	CHECK(strcmp(ui_tr("game.freebattle_level_max_help"), "game.freebattle_level_max_help"));
	CHECK(strcmp(ui_tr("game.freebattle_practice_help"), "game.freebattle_practice_help"));
	CHECK(strcmp(ui_tr("game.freebattle_ai_help"), "game.freebattle_ai_help"));
	ui_text_lang_load("en", NULL);
	CHECK(!strcmp(ui_tr("game.freebattle_level_max"), "Max level/stats"));
	CHECK(!strcmp(ui_tr("game.freebattle_ai_maks"), "Max"));
	/* v173: teks Practice/AI tidak lagi bilang level diskala */
	for (int i = 0; i < ui_text_count(); i++) {
		const char *id, *en, *de, *idn;
		ui_text_at(i, &id, &en, &de, &idn);
		if (!strcmp(id, "game.freebattle_practice_help") ||
		    !strcmp(id, "game.freebattle_ai_help")) {
			CHECK(!strstr(en, "scale its level"));
			CHECK(!strstr(en, "lowest enemy level"));
			CHECK(!strstr(idn, "levelnya diskala"));
			CHECK(!strstr(idn, "Practice menang"));
			CHECK(!strstr(idn, "paling rendah"));
			CHECK(strstr(idn, "tidak mengubah level") ||
			      strstr(idn, "tidak bergerak"));
		}
	}

	/* nama setting plain ID/EN + prompt restart/konfirmasi (in-game) */
	ui_text_lang_load("id", NULL);
	CHECK(!strcmp(ui_tr("display.resolution"), "Resolusi"));
	CHECK(!strcmp(ui_tr("display.sub3d"), "Render 3D (menu tetap)"));
	CHECK(!strcmp(ui_tr("display.mapped_cache"), "Cache mapped"));
	CHECK(!strcmp(ui_tr("display.smart_enhance"), "Filter layar"));
	CHECK(!strcmp(ui_tr("display.scale_full"), "Full"));
	CHECK(!strcmp(ui_tr("display.scale_smart"), "Smart"));
	CHECK(!strcmp(ui_tr("perf.freq_test"), "Mode performa"));
	CHECK(!strcmp(ui_tr("perf.diag_hitch"), "Log frame lambat"));
	CHECK(!strcmp(ui_tr("sec.diagnosis"), "Diagnosis"));
	CHECK(!strcmp(ui_tr("game.fps"), "FPS"));
	/* Native 90/120 experimental restored: label menu bar + panel note ID */
	CHECK(!strcmp(ui_tr("bar.fps90"), "Native 90 (eksperimental)"));
	CHECK(!strcmp(ui_tr("bar.fps120"), "Native 120 (eksperimental)"));
	CHECK(strstr(ui_tr("game.fps_help"), "90/120 eksperimental"));
	CHECK(strstr(ui_tr("game.fps_help"), "meminta mode layar 90/120 Hz"));
	CHECK(strstr(ui_tr("game.fps_exp_panel"), "meminta mode layar %d Hz"));
	CHECK(strstr(ui_tr("game.fps_exp_panel"), "%.0f Hz"));
	CHECK(!strcmp(ui_tr("restart.now"), "Restart sekarang"));
	CHECK(!strcmp(ui_tr("restart.later"), "Nanti"));
	CHECK(strstr(ui_tr("perf.freq_test_warn"), "panas"));
	CHECK(strstr(ui_tr("perf.freq_test_warn"), "baterai"));
	CHECK(strstr(ui_tr("display.resolution_warn"), "RAM"));
	ui_text_lang_load("en", NULL);
	CHECK(!strcmp(ui_tr("display.resolution"), "Resolution"));
	CHECK(!strcmp(ui_tr("display.mapped_cache"), "Cache mapped"));
	CHECK(!strcmp(ui_tr("display.smart_enhance"), "Screen filter"));
	CHECK(!strcmp(ui_tr("display.scale_full"), "Full"));
	CHECK(!strcmp(ui_tr("display.scale_smart"), "Smart"));
	CHECK(!strcmp(ui_tr("perf.freq_test"), "Performance mode"));
	CHECK(!strcmp(ui_tr("perf.diag_hitch"), "Slow-frame log"));
	CHECK(!strcmp(ui_tr("restart.now"), "Restart now"));
	CHECK(!strcmp(ui_tr("restart.later"), "Later"));
	CHECK(!strcmp(ui_tr("bar.fps90"), "Native 90 (experimental)"));
	CHECK(!strcmp(ui_tr("bar.fps120"), "Native 120 (experimental)"));
	CHECK(strstr(ui_tr("game.fps_help"), "90/120 experimental"));
	CHECK(strstr(ui_tr("game.fps_help"), "requests a 90/120 Hz display mode"));
	CHECK(strstr(ui_tr("game.fps_exp_panel"), "requests a %d Hz display mode"));
	for (int i = 0; i < ui_text_count(); i++) {
		const char *id, *en, *de, *idn;
		ui_text_at(i, &id, &en, &de, &idn);
		/* 90/120 experimental labels exist again (bar + panel note) */
		if (!strcmp(id, "bar.fps90")) CHECK(strstr(en, "90") && strstr(idn, "eksperimental"));
		if (!strcmp(id, "bar.fps120")) CHECK(strstr(en, "120") && strstr(idn, "eksperimental"));
		if (!strcmp(id, "game.fps_exp_panel")) CHECK(strstr(en, "Hz") && strstr(idn, "Hz"));
		CHECK(!strstr(en, "Gintama") && !strstr(idn, "Gintama"));
	}

	/* the glyph range check: the font is built with GetGlyphRangesDefault (Basic Latin + Latin-1), so every
	 * catalog character must decode below U+0100 -- a Japanese or Cyrillic string fails here */
	CHECK(ui_text_count() > 0);
	for (int i = 0; i < ui_text_count(); i++) {
		const char *id, *en, *de, *idn;
		ui_text_at(i, &id, &en, &de, &idn);
		CHECK(id && *id);
		CHECK(idn && *idn);   /* v49: every string has Indonesian, no silent English fallback */
		for (const char *s = en; s && *s; ) {
			unsigned cp = (unsigned char)*s;
			if (cp < 0x80) s++;
			else if ((cp & 0xE0) == 0xC0 && s[1]) { cp = ((cp & 0x1F) << 6) | ((unsigned char)s[1] & 0x3F); s += 2; }
			else { CHECK(0); break; }   /* a 3+-byte sequence is outside Latin-1 by construction */
			CHECK(cp < 0x100);
		}
		for (int which = 0; which < 2; which++)
		for (const char *s = which ? idn : de; s && *s; ) {
			unsigned cp = (unsigned char)*s;
			if (cp < 0x80) s++;
			else if ((cp & 0xE0) == 0xC0 && s[1]) { cp = ((cp & 0x1F) << 6) | ((unsigned char)s[1] & 0x3F); s += 2; }
			else { CHECK(0); break; }
			CHECK(cp < 0x100);
		}
	}

	if (fails) { printf("%d FAILED\n", fails); return 1; }
	printf("all passed\n");
	return 0;
}
