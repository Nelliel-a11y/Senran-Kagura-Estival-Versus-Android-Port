/* touch_controls_test.c - runtime/ui/touch_controls.h (UI-01n): the on-screen buttons' layout at the window sizes that
 * matter (the Deck, 720p, 1080p, a small window, a portrait one), what a finger presses, the sticks, the setting.
 * Build:
 *   cc -std=c99 -Wall -I ../ui touch_controls_test.c -lm -o /tmp/touch_controls_test && /tmp/touch_controls_test */
#include <stdio.h>
#include "touch_controls.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int overlap(const OsbCtrl *a, const OsbCtrl *b) {
	const float e = 0.01f;   /* (the face diamond's boxes meet corner to corner: rounding) */
	return a->x + e < b->x + b->w && b->x + e < a->x + a->w && a->y + e < b->y + b->h && b->y + e < a->y + a->h;
}
static float cxof(const OsbCtrl *c) { return c->x + c->w * 0.5f; }
static float cyof(const OsbCtrl *c) { return c->y + c->h * 0.5f; }

static void layout_checks_ex(float w, float h, float size, int menu, int preset) {
	OsbLayout L; osb_layout_ex(&L, w, h, size, menu, preset);
	CHECK(L.unit >= 44.0f || L.unit >= h / 9.0f - 0.01f);   /* a finger's target, unless the window is too small for it */
	const int controls = menu ? OSB_N : OSB_MENU;
	for (int i = 0; i < controls; i++) {
		const OsbCtrl *c = &L.c[i];
		if (c->w <= 0) continue;   /* hidden in this preset (Macro/Mobile NA etc. elsewhere) */
		CHECK(c->x >= 0 && c->y >= 0 && c->x + c->w <= w + 0.01f && c->y + c->h <= h + 0.01f);   /* on screen */
		for (int j = i + 1; j < controls; j++) if (overlap(c, &L.c[j])) { printf("  %gx%g: controls %d and %d overlap\n", w, h, i, j); CHECK(0); }
		/* each control's centre hits itself (the D-pad's centre is its dead zone, but still the D-pad) */
		CHECK(osb_hit(&L, cxof(c), cyof(c)) == i);
	}
	/* the left column on the left half, the right one on the right half */
	CHECK(cxof(&L.c[OSB_DPAD]) < w * 0.5f && cxof(&L.c[OSB_LSTICK]) < w * 0.5f && cxof(&L.c[OSB_L]) < w * 0.5f);
	CHECK(cxof(&L.c[OSB_CROSS]) > w * 0.5f && cxof(&L.c[OSB_RSTICK]) > w * 0.5f && cxof(&L.c[OSB_R]) > w * 0.5f);
	/* the screen's middle is the game's (front touch) */
	CHECK(osb_hit(&L, w * 0.5f, h * 0.4f) == -1);
	const OsbCtrl *select = &L.c[OSB_SELECT], *start = &L.c[OSB_START], *settings = &L.c[OSB_MENU];
	if (menu) {
		CHECK(settings->round && settings->w == settings->h && settings->w > 0.0f);
		CHECK(select->x + select->w < settings->x && settings->x + settings->w < start->x);
		CHECK(fabsf(cxof(settings) - w * 0.5f) < 0.01f && fabsf(cyof(settings) - cyof(select)) < 0.01f);
		CHECK(!osb_inside(settings, settings->x, settings->y, 0));
		CHECK(osb_bits(&L, OSB_MENU, cxof(settings), cyof(settings)) == 0);
	} else {
		CHECK(osb_hit(&L, w * 0.5f, cyof(select)) == -1);
		CHECK(fabsf(start->x - w * 0.5f - 0.1f * L.unit) < 0.01f);
	}
}
static void layout_checks(float w, float h, float size, int menu) { layout_checks_ex(w, h, size, menu, OSB_LAYOUT_STANDARD); }

/* the rule of UI-01n, as it was (no pad argument): the fail-before of UI-02e */
static int osb_visible_ui01n(int mode, int touch_last) { return mode == OSB_ON || (mode == OSB_AUTO && touch_last); }

int main(void) {
	CHECK(OSB_BIT_CROSS == 0x4000 && OSB_BIT_START == 0x8 && OSB_BIT_L == 0x100 && OSB_BIT_UP == 0x10);   /* (sceCtrl's values) */
	const float sizes[][2] = {{1280, 800}, {1280, 720}, {1920, 1080}, {960, 544}, {640, 400}, {2560, 1600}, {800, 1280}, {844, 390}};
	for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++)
		for (float s = 0.75f; s <= 1.5f; s += 0.25f) {
			layout_checks(sizes[i][0], sizes[i][1], s, 0);
			layout_checks(sizes[i][0], sizes[i][1], s, 1);
			/* (v12) the other presets at the same sizes: on screen, no overlaps, centres hit themselves */
			layout_checks_ex(sizes[i][0], sizes[i][1], s, 1, OSB_LAYOUT_COMPACT);
			layout_checks_ex(sizes[i][0], sizes[i][1], s, 1, OSB_LAYOUT_WIDE);
		}
	/* (v12) standard is the old layout coordinate for coordinate, and the presets move the columns as named:
	 * compact to the edges, wide in from the sides (notch clearance) -- same unit in all three */
	{	OsbLayout A, B, C, D;
		osb_layout(&A, 2400, 1080, 1.0f, 1);
		osb_layout_ex(&B, 2400, 1080, 1.0f, 1, OSB_LAYOUT_STANDARD);
		osb_layout_ex(&C, 2400, 1080, 1.0f, 1, OSB_LAYOUT_COMPACT);
		osb_layout_ex(&D, 2400, 1080, 1.0f, 1, OSB_LAYOUT_WIDE);
		CHECK(A.unit == B.unit && B.unit == C.unit && C.unit == D.unit);
		for (int i = 0; i < OSB_N; i++)
			CHECK(A.c[i].x == B.c[i].x && A.c[i].y == B.c[i].y && A.c[i].w == B.c[i].w && A.c[i].h == B.c[i].h);
		CHECK(C.c[OSB_LSTICK].x < A.c[OSB_LSTICK].x && C.c[OSB_L].y < A.c[OSB_L].y);
		CHECK(C.c[OSB_DPAD].y > A.c[OSB_DPAD].y);   /* (compact: the D-pad closer to the stick below it) */
		CHECK(D.c[OSB_LSTICK].x > A.c[OSB_LSTICK].x && D.c[OSB_RSTICK].x < A.c[OSB_RSTICK].x);
		CHECK(D.c[OSB_DPAD].y < A.c[OSB_DPAD].y);   /* (wide: more air between the rows) */
		CHECK(osb_layout_preset_parse("compact") == OSB_LAYOUT_COMPACT && osb_layout_preset_parse("wide") == OSB_LAYOUT_WIDE);
		CHECK(osb_layout_preset_parse("standard") == OSB_LAYOUT_STANDARD && osb_layout_preset_parse(0) == OSB_LAYOUT_STANDARD);
		CHECK(osb_layout_preset_parse("junk") == OSB_LAYOUT_STANDARD);
		CHECK(!strcmp(osb_layout_preset_name(OSB_LAYOUT_COMPACT), "compact") && !strcmp(osb_layout_preset_name(OSB_LAYOUT_WIDE), "wide"));
		CHECK(!strcmp(osb_layout_preset_name(OSB_LAYOUT_STANDARD), "standard") && !strcmp(osb_layout_preset_name(99), "standard"));
	}
	/* (v89) opacity: clamped to 0.05..1, junk is the opaque default */
	CHECK(osb_alpha_clamp(1.0f) == 1.0f && osb_alpha_clamp(0.5f) == 0.5f && osb_alpha_clamp(0.15f) == 0.15f);
	CHECK(osb_alpha_clamp(0.0f) == 0.05f && osb_alpha_clamp(-3.0f) == 0.05f && osb_alpha_clamp(7.0f) == 1.0f);
	CHECK(osb_alpha_clamp(0.0f / 0.0f) == 1.0f);
	CHECK(osb_alpha_clamp(0.05f) == 0.05f && osb_alpha_clamp(0.049f) == 0.05f && osb_alpha_clamp(0.15f) == 0.15f);
	CHECK(osb_alpha_parse("") == 1.0f && osb_alpha_parse("junk") == 1.0f && osb_alpha_parse(0) == 1.0f);
	CHECK(osb_alpha_parse("0") == 0.05f && osb_alpha_parse("0.05") == 0.05f && osb_alpha_parse("0.15") == 0.15f && osb_alpha_parse("1") == 1.0f);
	CHECK(osb_btn_alpha(0.05f, 1.0f) == 0.05f && osb_btn_alpha(1.0f, 0.05f) == 0.05f);
	CHECK(fabsf(osb_btn_alpha(0.05f, 0.05f) - 0.0025f) < 1e-6f);
	CHECK(osb_alpha_byte(255, 0.05f) == 13 && osb_alpha_byte(205, 0.05f) == 10 && osb_alpha_byte(238, 0.05f) == 12);
	CHECK(osb_alpha_byte(215, 0.05f) == 11 && osb_alpha_byte(250, 0.05f) == 13);
	CHECK(osb_alpha_edit_floor(0.05f, 1) == 0.35f && osb_alpha_edit_floor(0.05f, 0) == 0.05f && osb_alpha_edit_floor(0.5f, 1) == 0.5f);
	/* (Senran v49) per-button opacity: key per mode+ctrl, multiplier on the global alpha */
	{ char k[64];
		osb_alpha_key(k, sizeof k, OSB_TOUCH_EMULATOR, OSB_SQUARE); CHECK(!strcmp(k, "osb_alpha_emulator_square"));
		osb_alpha_key(k, sizeof k, OSB_TOUCH_MACRO, OSB_NA1); CHECK(!strcmp(k, "osb_alpha_macro_na1"));
		osb_alpha_key(k, sizeof k, OSB_TOUCH_MOBILE, OSB_CUSTOM7); CHECK(!strcmp(k, "osb_alpha_mobile_custom7"));
		osb_alpha_key(k, sizeof k, OSB_TOUCH_MOBILE, OSB_MENU); CHECK(!strcmp(k, "osb_alpha_mobile_menu"));
		osb_alpha_key(k, sizeof k, OSB_TOUCH_MOBILE, OSB_AERIAL); CHECK(!strcmp(k, "osb_alpha_mobile_aerial"));
		osb_alpha_key(k, sizeof k, OSB_TOUCH_MACRO, OSB_AERIAL); CHECK(!strcmp(k, "osb_alpha_macro_aerial"));
		osb_alpha_key(k, sizeof k, OSB_TOUCH_MOBILE, OSB_FRANTIC); CHECK(!strcmp(k, "osb_alpha_mobile_frantic")); }
	CHECK(osb_btn_alpha(1.0f, 1.0f) == 1.0f && osb_btn_alpha(1.0f, 0.5f) == 0.5f);
	CHECK(osb_btn_alpha(0.5f, 0.5f) == 0.25f && osb_btn_alpha(0.5f, 1.0f) == 0.5f);
	CHECK(osb_btn_alpha(1.0f, 0.0f) == 0.05f && osb_btn_alpha(7.0f, 7.0f) == 1.0f);
	CHECK(osb_btn_alpha(0.0f / 0.0f, 0.0f / 0.0f) == 1.0f);
	/* (Senran v88) drawn-alpha bases: the grey quad (base 255) must not sit
	 * on the v86 light under-fill, or the composite reads stronger than the
	 * slider (50% -> ~70%, 15% -> ~25%: the bug). With the under-fill
	 * skipped the effective alpha is the slider value itself, for the
	 * global slider, a per-button slider, and both together. */
	CHECK(OSB_FILL_ALPHA_BASE == 205 && OSB_LIT_ALPHA_BASE == 238);
	CHECK(OSB_EDGE_ALPHA_BASE == 215 && OSB_INK_ALPHA_BASE == 250 && OSB_GREY_ALPHA_BASE == 255);
	CHECK(OSB_GREY_IMAGE_ALPHA_BASE == 128 && osb_alpha_byte(OSB_GREY_IMAGE_ALPHA_BASE, osb_btn_alpha(1.0f, 1.0f)) == 128 && osb_alpha_byte(OSB_GREY_IMAGE_ALPHA_BASE, osb_btn_alpha(0.5f, 1.0f)) == 64);   /* vc200 gambar tombol 50% saat setting 100%; default slider 50% -> efektif 64/255=25% */
	CHECK(!osb_underfill_drawn(1) && osb_underfill_drawn(0));   /* grey drawn: no under-fill; atlas failed: v86 stack */
	{ const float slider[3] = {1.0f, 0.5f, 0.15f};
	  for (int k = 0; k < 3; k++) {
		const float ba = osb_btn_alpha(slider[k], 1.0f);
		const float grey = osb_alpha_byte(OSB_GREY_ALPHA_BASE, ba) / 255.0f;
		const float under = osb_alpha_byte(OSB_FILL_ALPHA_BASE, ba) / 255.0f;
		CHECK(fabsf(grey - slider[k]) < 0.01f);   /* effective == slider, within byte rounding */
		if (slider[k] < 1.0f) CHECK(osb_alpha_composite(under, grey) > slider[k] + 0.09f);   /* the old stack, for the record */
	  }
	  CHECK(fabsf(osb_alpha_composite(205.0f / 255 * 0.5f, 0.5f) - 0.70f) < 0.01f);
	  CHECK(fabsf(osb_alpha_composite(205.0f / 255 * 0.15f, 0.15f) - 0.25f) < 0.01f);
	  /* pressed tint / label / edge ride the same ba, no layer left at 255 */
	  CHECK(osb_alpha_byte(OSB_GREY_ALPHA_BASE, osb_btn_alpha(0.5f, 1.0f)) == 128);
	  CHECK(osb_alpha_byte(OSB_EDGE_ALPHA_BASE, osb_btn_alpha(0.5f, 1.0f)) == 108);
	  CHECK(osb_alpha_byte(OSB_GREY_ALPHA_BASE, osb_btn_alpha(1.0f, 0.15f)) == 38);
	  CHECK(osb_alpha_byte(OSB_GREY_ALPHA_BASE, osb_btn_alpha(0.5f, 0.5f)) == 64);
	  CHECK(osb_alpha_byte(OSB_GREY_ALPHA_BASE, osb_btn_alpha(0.15f, 0.15f)) == 6);
	  CHECK(osb_alpha_byte(255, 1.0f) == 255 && osb_alpha_byte(255, 0.0f) == 0);
	  CHECK(osb_alpha_byte(-5, 1.0f) == 0 && osb_alpha_byte(999, 1.0f) == 255);
	  CHECK(osb_alpha_byte(255, 7.0f) == 255 && osb_alpha_byte(255, 0.0f / 0.0f) == 0); }
	/* (Senran v88) the D-pad shuriken has no under-fill/circle body: its
	 * base matches the light fill/lit bases, never the grey circles' 255 */
	CHECK(OSB_DPAD_ALPHA_BASE == OSB_FILL_ALPHA_BASE && OSB_DPAD_LIT_ALPHA_BASE == OSB_LIT_ALPHA_BASE);
	CHECK(OSB_DPAD_ALPHA_BASE < OSB_GREY_ALPHA_BASE && OSB_DPAD_LIT_ALPHA_BASE < OSB_GREY_ALPHA_BASE);
	CHECK(osb_alpha_byte(OSB_DPAD_ALPHA_BASE, osb_btn_alpha(0.5f, 1.0f)) == 103);
	CHECK(osb_alpha_byte(OSB_DPAD_LIT_ALPHA_BASE, osb_btn_alpha(0.5f, 1.0f)) == 119);

	OsbLayout L; osb_layout(&L, 1280, 800, 1.0f, 0);
	CHECK(L.unit > 67.9f && L.unit < 68.1f);   /* the Deck: 800 * 0.085 */
	/* the face buttons in the Vita's diamond: Triangle up, Cross down, Square left, Circle right */
	CHECK(cyof(&L.c[OSB_TRIANGLE]) < cyof(&L.c[OSB_CROSS]) && cxof(&L.c[OSB_SQUARE]) < cxof(&L.c[OSB_CIRCLE]));
	CHECK(osb_bits(&L, OSB_CROSS, cxof(&L.c[OSB_CROSS]), cyof(&L.c[OSB_CROSS])) == OSB_BIT_CROSS);
	CHECK(osb_bits(&L, OSB_START, 0, 0) == OSB_BIT_START);
	CHECK(osb_bits(&L, OSB_LSTICK, 0, 0) == 0);
	CHECK(osb_bits(&L, -1, 0, 0) == 0);
	/* a little outside a face button still presses it */
	{	const OsbCtrl *c = &L.c[OSB_CIRCLE];
		CHECK(osb_hit(&L, c->x + c->w + L.unit * 0.1f, cyof(c)) == OSB_CIRCLE); }
	/* the D-pad: eight ways, a dead centre */
	{	const OsbCtrl *d = &L.c[OSB_DPAD]; const float x = cxof(d), y = cyof(d), u = L.unit;
		CHECK(osb_bits(&L, OSB_DPAD, x, y) == 0);
		CHECK(osb_bits(&L, OSB_DPAD, x, y - u) == OSB_BIT_UP);
		CHECK(osb_bits(&L, OSB_DPAD, x, y + u) == OSB_BIT_DOWN);
		CHECK(osb_bits(&L, OSB_DPAD, x - u, y) == OSB_BIT_LEFT);
		CHECK(osb_bits(&L, OSB_DPAD, x + u, y) == OSB_BIT_RIGHT);
		CHECK(osb_bits(&L, OSB_DPAD, x + u, y - u) == (OSB_BIT_UP | OSB_BIT_RIGHT));
		CHECK(osb_bits(&L, OSB_DPAD, x - u, y + u) == (OSB_BIT_DOWN | OSB_BIT_LEFT));
		CHECK(osb_bits(&L, OSB_DPAD, x + u, y - u * 0.2f) == OSB_BIT_RIGHT); }   /* (mostly right: right only) */
	/* the sticks */
	{	const OsbCtrl *s = &L.c[OSB_LSTICK]; unsigned char sx, sy; const float r = s->w * 0.5f;
		osb_stick(s, cxof(s), cyof(s), &sx, &sy); CHECK(sx == 128 && sy == 128);
		osb_stick(s, cxof(s) + r, cyof(s), &sx, &sy); CHECK(sx == 255 && sy == 128);
		osb_stick(s, cxof(s), cyof(s) - r, &sx, &sy); CHECK(sx == 128 && sy == 1);
		osb_stick(s, cxof(s) - 5 * r, cyof(s), &sx, &sy); CHECK(sx == 1 && sy == 128);   /* beyond the ring: full tilt */
		osb_stick(s, cxof(s) + r * 0.5f, cyof(s) + r * 0.5f, &sx, &sy); CHECK(sx > 185 && sx < 195 && sy > 185 && sy < 195); }
	/* (v12) the touch stick through sensitivity / dead zone: the defaults are osb_stick byte for byte */
	{	const OsbCtrl *st = &L.c[OSB_LSTICK]; const float r = st->w * 0.5f;
		for (int i = -8; i <= 8; i++) for (int j = -8; j <= 8; j++) {
			unsigned char ax, ay, bx, by;
			osb_stick(st, cxof(st) + i * r / 4.0f, cyof(st) + j * r / 4.0f, &ax, &ay);
			osb_stick_ex(st, cxof(st) + i * r / 4.0f, cyof(st) + j * r / 4.0f, 1.0f, 0.0f, &bx, &by);
			CHECK(ax == bx && ay == by);
		}
		unsigned char sx, sy;
		/* dead zone: inside it centred, its edge stretched to nothing, full tilt still full */
		osb_stick_ex(st, cxof(st) + r * 0.1f, cyof(st), 1.0f, 0.2f, &sx, &sy); CHECK(sx == 128 && sy == 128);
		osb_stick_ex(st, cxof(st) + r * 0.2f, cyof(st), 1.0f, 0.2f, &sx, &sy); CHECK(sx == 128 && sy == 128);
		osb_stick_ex(st, cxof(st) + r * 0.6f, cyof(st), 1.0f, 0.2f, &sx, &sy); CHECK(sx > 190 && sx < 194 && sy == 128);   /* (0.6-0.2)/0.8 = half tilt */
		osb_stick_ex(st, cxof(st) + r, cyof(st), 1.0f, 0.2f, &sx, &sy); CHECK(sx == 255 && sy == 128);
		osb_stick_ex(st, cxof(st) + r * 0.14f, cyof(st) + r * 0.14f, 1.0f, 0.2f, &sx, &sy); CHECK(sx == 128 && sy == 128);   /* (radial: ~0.198 out) */
		/* sensitivity: above 1 full tilt sooner (and clamped), below 1 never quite; past the ring stays full */
		osb_stick_ex(st, cxof(st) + r * 0.5f, cyof(st), 2.0f, 0.0f, &sx, &sy); CHECK(sx == 255 && sy == 128);
		osb_stick_ex(st, cxof(st) + r, cyof(st), 0.5f, 0.0f, &sx, &sy); CHECK(sx > 190 && sx < 194 && sy == 128);
		osb_stick_ex(st, cxof(st) - 5 * r, cyof(st), 1.0f, 0.2f, &sx, &sy); CHECK(sx == 1 && sy == 128);
		osb_stick_ex(st, cxof(st), cyof(st) - r * 0.5f, 1.0f, 0.0f, &sx, &sy); CHECK(sx == 128 && sy > 63 && sy < 67);
		/* junk settings fall back, never NaN bytes */
		osb_stick_ex(st, cxof(st) + r, cyof(st), 0.0f, -1.0f, &sx, &sy); CHECK(sx == 255 && sy == 128);
	}
	/* (v12) vibrate: a newly held button ticks, a stick never does, a burst is throttled */
	{	const unsigned cross = 1u << OSB_CROSS, circle = 1u << OSB_CIRCLE, lstick = 1u << OSB_LSTICK, menu = 1u << OSB_MENU;
		CHECK(osb_vibrate_due(0, cross, 0, 1000));
		CHECK(!osb_vibrate_due(cross, cross, 0, 1000));          /* (still held: no repeat) */
		CHECK(!osb_vibrate_due(cross, 0, 0, 1000));              /* (released: nothing) */
		CHECK(osb_vibrate_due(cross, circle, 0, 1000));          /* (slid onto another face button) */
		CHECK(osb_vibrate_due(0, menu, 0, 1000));                /* (the menu button is a button) */
		CHECK(!osb_vibrate_due(0, lstick, 0, 1000));             /* (a stick landing: no tick) */
		CHECK(!osb_vibrate_due(lstick, lstick, 0, 1000));
		CHECK(osb_vibrate_due(lstick, lstick | cross, 0, 1000)); /* (a button while the stick is held) */
		CHECK(!osb_vibrate_due(0, cross, 1000, 1030));           /* (throttled: under 60 ms) */
		CHECK(osb_vibrate_due(0, cross, 1000, 1060));
	}
	/* size: bigger, clamped */
	{	OsbLayout B; osb_layout(&B, 1280, 800, 1.5f, 0); CHECK(B.unit > L.unit && B.unit <= 800 / 9.0f + 0.01f);
		OsbLayout C; osb_layout(&C, 1280, 800, 9.0f, 0); CHECK(C.unit == B.unit);
		OsbLayout D; osb_layout(&D, 1280, 800, 0.0f, 0); CHECK(D.unit == L.unit); }   /* (unset: the default) */
	/* the setting and when they show */
	CHECK(osb_mode_parse("on") == OSB_ON && osb_mode_parse("off") == OSB_OFF && osb_mode_parse("auto") == OSB_AUTO);
	CHECK(osb_mode_parse(0) == OSB_AUTO && osb_mode_parse("junk") == OSB_AUTO);
	CHECK(osb_visible(OSB_ON, 0, 0) && !osb_visible(OSB_OFF, 1, 0) && osb_visible(OSB_AUTO, 1, 0) && !osb_visible(OSB_AUTO, 0, 0));
	/* (UI-02e) a touch with a controller connected (a Steam Deck): auto keeps them away -- before, "touch_last" alone
	 * showed them (the rule as it was, kept here as the fail-before: it says shown) */
	{	CHECK(osb_visible_ui01n(OSB_AUTO, 1) == 1);   /* (the old rule: a touch with a pad connected -> shown: the defect) */
		CHECK(!osb_visible(OSB_AUTO, 1, 1)); }
	CHECK(osb_visible(OSB_ON, 0, 1));    /* (on: shown with a pad too) */
	CHECK(!osb_visible(OSB_OFF, 1, 1));
	CHECK(osb_visible(OSB_AUTO, 1, 0));  /* (the pad unplugged, then a touch: shown again) */
	/* next update "Tulisan tombol": on = every word; off = icon only
	 * for all buttons except Select/Start (always labelled, custom
	 * label included); the layout editor keeps every word. */
	for (int i = 0; i < OSB_N; i++) {
		CHECK(osb_label_visible(1, 0, i));
		CHECK(osb_label_visible(0, 1, i));
		CHECK(osb_label_visible(0, 0, i) == (i == OSB_SELECT || i == OSB_START));
	}

	/* (Senran v41) Mobile: action cluster right, small D-pad above joystick home, NA bits together */
	{
		OsbLayout M; osb_layout_ex(&M, 2400, 1080, 1.0f, 1, OSB_LAYOUT_MOBILE);
		CHECK(osb_touch_mode_parse("mobile") == OSB_TOUCH_MOBILE && osb_touch_mode_parse("macro") == OSB_TOUCH_MACRO);
		CHECK(!strcmp(osb_touch_mode_name(OSB_TOUCH_MOBILE), "mobile"));
		CHECK(M.c[OSB_RSTICK].w == 0 && M.c[OSB_DPAD].w > 0 && M.c[OSB_DPAD].w < M.c[OSB_LSTICK].w);
		CHECK(cyof(&M.c[OSB_DPAD]) < cyof(&M.c[OSB_LSTICK]));   /* above the joystick */
		CHECK(cxof(&M.c[OSB_SQUARE]) > 1200 && M.c[OSB_SQUARE].w > M.c[OSB_TRIANGLE].w);   /* big Attack */
		CHECK(osb_bits(&M, OSB_NA1, 0, 0) == (OSB_BIT_L | OSB_BIT_SQUARE));
		CHECK(osb_bits(&M, OSB_LOCKON, 0, 0) == OSB_BIT_UP && osb_bits(&M, OSB_LIMIT, 0, 0) == OSB_BIT_DOWN);
		/* v197: no Limit in the Mobile default (fresh/reset); the control
		 * and its bit/name stay, Macro Limit Break keeps its box, and a
		 * saved custom Limit placement (pos or scale) restores the old
		 * box for window_osb_apply_custom to apply the saved values over.
		 * Other buttons' positions / label / opacity alone never do. */
		CHECK(M.c[OSB_LIMIT].w == 0 && M.c[OSB_LIMIT].h == 0);
		CHECK(!strcmp(M.c[OSB_LIMIT].label, "Limit") && !strcmp(osb_ctrl_name(OSB_LIMIT), "limit"));
		CHECK(osb_hit(&M, 0.4f * M.unit + 10, 0.4f * M.unit + 10) != OSB_LIMIT);
		{ OsbLayout G; osb_layout_ex(&G, 2400, 1080, 1.0f, 1, OSB_LAYOUT_MACRO);
		  CHECK(G.c[OSB_LIMIT].w > 0 && !strcmp(G.c[OSB_LIMIT].label, "Limit Break"));
		  CHECK(!osb_mobile_limit_restore(&G, 0.5, 0.5, 1.0f)); }   /* Macro never restored/hidden here */
		CHECK(!osb_limit_saved_custom(-1, -1, 1.0f));
		CHECK(osb_limit_saved_custom(0.5, 0.5, 1.0f) && osb_limit_saved_custom(-1, -1, 1.5f));
		CHECK(!osb_limit_saved_custom(1.5, 0.5, 1.0f) && !osb_limit_saved_custom(0.5, -1, 1.0f));
		{ OsbLayout R; osb_layout_ex(&R, 2400, 1080, 1.0f, 1, OSB_LAYOUT_MOBILE);
		  CHECK(!osb_mobile_limit_restore(&R, -1, -1, 1.0f) && R.c[OSB_LIMIT].w == 0);   /* fresh/reset */
		  CHECK(osb_mobile_limit_restore(&R, 0.5, 0.5, 1.0f));
		  CHECK(R.c[OSB_LIMIT].w > 1.6f * R.unit && R.c[OSB_LIMIT].w < 1.8f * R.unit);
		  CHECK(R.c[OSB_LIMIT].bit == OSB_BIT_DOWN && !strcmp(R.c[OSB_LIMIT].label, "Limit"));
		  CHECK(osb_hit(&R, cxof(&R.c[OSB_LIMIT]), cyof(&R.c[OSB_LIMIT])) == OSB_LIMIT);
		  CHECK(!osb_mobile_limit_restore(&R, 0.5, 0.5, 1.0f)); }   /* already restored: no-op */
		{ OsbLayout R; osb_layout_ex(&R, 2400, 1080, 1.0f, 1, OSB_LAYOUT_MOBILE);
		  CHECK(osb_mobile_limit_restore(&R, -1, -1, 0.5f) && R.c[OSB_LIMIT].w > 0); }   /* scale-only saved */
		/* vc200 per-button on/off: default on, off = no hit/no bits but
		 * editor hit still selects it; analog off kills joystick route;
		 * explicit Limit ON restores it, menu/camera not toggleable. */
		{ char k[64]; osb_on_key(k, sizeof k, OSB_TOUCH_MOBILE, OSB_LSTICK); CHECK(!strcmp(k, "osb_on_mobile_lstick"));
		  osb_on_key(k, sizeof k, OSB_TOUCH_MACRO, OSB_DPAD); CHECK(!strcmp(k, "osb_on_macro_dpad")); }
		CHECK(osb_on_parse("") == -1 && osb_on_parse("junk") == -1 && osb_on_parse(NULL) == -1);
		CHECK(osb_on_parse("0") == 0 && osb_on_parse("off") == 0 && osb_on_parse("1") == 1 && osb_on_parse("on") == 1);
		CHECK(osb_on_toggleable(OSB_SQUARE) && osb_on_toggleable(OSB_LSTICK) && osb_on_toggleable(OSB_DPAD) && osb_on_toggleable(OSB_LIMIT));
		CHECK(!osb_on_toggleable(OSB_MENU) && !osb_on_toggleable(OSB_CAMERA));
		{ OsbLayout R; osb_layout_ex(&R, 2400, 1080, 1.0f, 1, OSB_LAYOUT_MOBILE);
		  for (int i = 0; i < OSB_N; i++) CHECK(!R.c[i].disabled);   /* defaults on */
		  CHECK(osb_mobile_limit_restore_ex(&R, -1, -1, 1.0f, 1) && R.c[OSB_LIMIT].w > 0);   /* explicit ON */
		  R.c[OSB_SQUARE].disabled = 1; R.c[OSB_DPAD].disabled = 1; R.c[OSB_LSTICK].disabled = 1;
		  CHECK(osb_hit(&R, cxof(&R.c[OSB_SQUARE]), cyof(&R.c[OSB_SQUARE])) != OSB_SQUARE);
		  CHECK(osb_hit_edit(&R, cxof(&R.c[OSB_SQUARE]), cyof(&R.c[OSB_SQUARE])) == OSB_SQUARE);
		  CHECK(osb_bits(&R, OSB_SQUARE, 0, 0) == 0 && osb_bits(&R, OSB_DPAD, cxof(&R.c[OSB_DPAD]) + R.unit, cyof(&R.c[OSB_DPAD])) == 0);
		  CHECK(osb_hit(&R, cxof(&R.c[OSB_DPAD]), cyof(&R.c[OSB_DPAD])) != OSB_DPAD);
		  CHECK(osb_finger_route_ex(OSB_TOUCH_MOBILE, OSB_CAM_AREA_FULL, 1, -1, 1, 300, 900, 2400, 1080, 0) == OSB_ROUTE_CAMERA);
		  CHECK(osb_finger_route_ex(OSB_TOUCH_MOBILE, OSB_CAM_AREA_FULL, 1, -1, 1, 300, 900, 2400, 1080, 1) == OSB_ROUTE_JOYSTICK);
		  R.c[OSB_SQUARE].disabled = 0;   /* back on restores hit+bits */
		  CHECK(osb_hit(&R, cxof(&R.c[OSB_SQUARE]), cyof(&R.c[OSB_SQUARE])) == OSB_SQUARE);
		  CHECK(osb_bits(&R, OSB_SQUARE, 0, 0) == OSB_BIT_SQUARE);
		  CHECK(!strcmp(osb_ctrl_display_name(&R, OSB_LSTICK), "Analog"));
		  CHECK(!strcmp(osb_ctrl_display_name(&R, OSB_DPAD), "D-pad")); }
		for (int i = 0; i < OSB_N; i++) { const OsbCtrl *c = &M.c[i]; if (c->w <= 0) continue;
			CHECK(c->x >= 0 && c->y >= 0 && c->x + c->w <= 2400.01f && c->y + c->h <= 1080.01f);
			if (i == OSB_CAMERA) { CHECK(osb_hit(&M, cxof(c), cyof(c)) == -1); CHECK(osb_hit_edit(&M, cxof(c), cyof(c)) == OSB_CAMERA); CHECK(!strcmp(osb_ctrl_name(i), "camera")); continue; }
			CHECK(osb_hit(&M, cxof(c), cyof(c)) == i);
			for (int j = i + 1; j < OSB_N; j++) if (M.c[j].w > 0 && overlap(c, &M.c[j])) { printf("  mobile controls %d and %d overlap\n", i, j); CHECK(0); }
			else if (M.c[j].w > 0 && c->round && M.c[j].round && i != OSB_LSTICK && j != OSB_LSTICK) {
				const float dx = cxof(c) - cxof(&M.c[j]), dy = cyof(c) - cyof(&M.c[j]);
				const float gap = sqrtf(dx * dx + dy * dy) - (c->w + M.c[j].w) * 0.5f;
				if (gap < M.unit * 0.25f) { printf("  mobile hit areas %d and %d only %.1f apart\n", i, j, gap); CHECK(0); } }
		}
	}
	/* (Senran v44) custom macro slots: hidden in the bare layout, names stable, and once
	 * activated (window.c sets box+bits) they hit above a stick and press their combination */
	{
		OsbLayout C; osb_layout_ex(&C, 2400, 1080, 1.0f, 1, OSB_LAYOUT_MOBILE);
		CHECK(OSB_CAMERA == OSB_CUSTOM0 + 8 && OSB_AERIAL == OSB_CAMERA + 1 && OSB_AERIAL == 26 && OSB_FRANTIC == 27 && OSB_N == OSB_FRANTIC + 1 && OSB_N == 28 && OSB_CUSTOM_N == 8);   /* v86 appended, indices before it unchanged */
		for (int i = 0; i < 8; i++) { CHECK(C.c[OSB_CUSTOM0 + i].w == 0); CHECK(C.c[OSB_CUSTOM0 + i].label[0] == 'M'); }
		CHECK(!strcmp(osb_ctrl_name(OSB_CUSTOM0), "custom0") && !strcmp(osb_ctrl_name(OSB_CUSTOM7), "custom7"));
		/* activate M1 over the joystick home, as window_osb_apply_custom + a drag would */
		OsbCtrl *m = &C.c[OSB_CUSTOM0];
		*m = (OsbCtrl){cxof(&C.c[OSB_LSTICK]) - 50, cyof(&C.c[OSB_LSTICK]) - 50, 100, 100, 1, OSB_BIT_L | OSB_BIT_R | OSB_BIT_CROSS, "M1", 1.0f};
		CHECK(osb_hit(&C, cxof(m), cyof(m)) == OSB_CUSTOM0);   /* macro wins over the stick under it */
		CHECK(osb_bits(&C, OSB_CUSTOM0, cxof(m), cyof(m)) == (OSB_BIT_L | OSB_BIT_R | OSB_BIT_CROSS));
	}
	/* (Senran v86) Skill 1/Skill 2/Secret labels + Aerial (R+Circle in one
	 * sample) in Macro/Mobile; Emulator keeps the Vita layout (both hidden) */
	{
		OsbLayout M; osb_layout_ex(&M, 2400, 1080, 1.0f, 1, OSB_LAYOUT_MOBILE);
		CHECK(!strcmp(M.c[OSB_NA1].label, "Skill 1") && !strcmp(M.c[OSB_NA2].label, "Skill 2") && !strcmp(M.c[OSB_NA3].label, "Secret"));
		CHECK(!strcmp(M.c[OSB_AERIAL].label, "Aerial") && !strcmp(osb_ctrl_name(OSB_AERIAL), "aerial"));
		CHECK(!strcmp(M.c[OSB_L].label, "Tenshin") && osb_bits(&M, OSB_L, 0, 0) == OSB_BIT_L);   /* v87 rename, same function */
		CHECK(osb_bits(&M, OSB_AERIAL, 0, 0) == (OSB_BIT_R | OSB_BIT_CIRCLE));   /* same sample: both bits together */
		CHECK(!strcmp(M.c[OSB_FRANTIC].label, "Frantic") && !strcmp(osb_ctrl_name(OSB_FRANTIC), "frantic"));
		CHECK(osb_bits(&M, OSB_FRANTIC, 0, 0) == (OSB_BIT_R | OSB_BIT_TRIANGLE));   /* v107 exactly R+Triangle */
		CHECK(osb_hit(&M, cxof(&M.c[OSB_FRANTIC]), cyof(&M.c[OSB_FRANTIC])) == OSB_FRANTIC);
		CHECK(osb_hit_edit(&M, cxof(&M.c[OSB_FRANTIC]), cyof(&M.c[OSB_FRANTIC])) == OSB_FRANTIC);
		CHECK(cyof(&M.c[OSB_FRANTIC]) < cyof(&M.c[OSB_NA1]));   /* v109 screenshot: Frantic above Skill 1 arc */
		CHECK(osb_hit(&M, cxof(&M.c[OSB_AERIAL]), cyof(&M.c[OSB_AERIAL])) == OSB_AERIAL);
		CHECK(osb_hit_edit(&M, cxof(&M.c[OSB_AERIAL]), cyof(&M.c[OSB_AERIAL])) == OSB_AERIAL);   /* draggable in edit */
		CHECK(cxof(&M.c[OSB_AERIAL]) < cxof(&M.c[OSB_NA2]) && cyof(&M.c[OSB_AERIAL]) > cyof(&M.c[OSB_NA2]));   /* v109 screenshot: Aerial left/below Skill 2 */
		CHECK(M.c[OSB_AERIAL].w == M.c[OSB_NA2].w);
		OsbLayout G; osb_layout_ex(&G, 2400, 1080, 1.0f, 1, OSB_LAYOUT_MACRO);
		CHECK(!strcmp(G.c[OSB_NA1].label, "Skill 1") && !strcmp(G.c[OSB_NA2].label, "Skill 2") && !strcmp(G.c[OSB_NA3].label, "Secret"));
		CHECK(!strcmp(G.c[OSB_SQUARE].label, "Attack") && !strcmp(G.c[OSB_TRIANGLE].label, "Heavy"));
		CHECK(!strcmp(G.c[OSB_L].label, "Tenshin") && osb_bits(&G, OSB_L, 0, 0) == OSB_BIT_L);
		CHECK(osb_bits(&G, OSB_AERIAL, 0, 0) == (OSB_BIT_R | OSB_BIT_CIRCLE));
		CHECK(osb_bits(&G, OSB_FRANTIC, 0, 0) == (OSB_BIT_R | OSB_BIT_TRIANGLE) && !strcmp(G.c[OSB_FRANTIC].label, "Frantic"));
		CHECK(osb_hit(&G, cxof(&G.c[OSB_FRANTIC]), cyof(&G.c[OSB_FRANTIC])) == OSB_FRANTIC && G.c[OSB_FRANTIC].w == G.c[OSB_AERIAL].w);
		CHECK(osb_hit(&G, cxof(&G.c[OSB_AERIAL]), cyof(&G.c[OSB_AERIAL])) == OSB_AERIAL);
		CHECK(fabsf(cxof(&G.c[OSB_AERIAL]) - cxof(&G.c[OSB_NA3])) < 0.01f && cyof(&G.c[OSB_AERIAL]) > cyof(&G.c[OSB_NA3]));   /* below Secret, same column */
		CHECK(G.c[OSB_AERIAL].w == G.c[OSB_NA3].w);
		for (int i = 0; i < OSB_N; i++) { const OsbCtrl *c = &G.c[i]; if (c->w <= 0) continue;
			CHECK(c->x >= 0 && c->y >= 0 && c->x + c->w <= 2400.01f && c->y + c->h <= 1080.01f);
			CHECK(osb_hit(&G, cxof(c), cyof(c)) == i);
			for (int j = i + 1; j < OSB_N; j++) if (G.c[j].w > 0 && overlap(c, &G.c[j])) { printf("  macro controls %d and %d overlap\n", i, j); CHECK(0); }
		}
		OsbLayout E; osb_layout_ex(&E, 2400, 1080, 1.0f, 1, OSB_LAYOUT_STANDARD);
		CHECK(E.c[OSB_FRANTIC].w == 0 && E.c[OSB_AERIAL].w == 0 && E.c[OSB_NA1].w == 0 && E.c[OSB_NA2].w == 0 && E.c[OSB_NA3].w == 0);   /* Emulator: Vita only */
		CHECK(!strcmp(E.c[OSB_SQUARE].label, "Square") && !strcmp(E.c[OSB_TRIANGLE].label, "Triangle"));
		CHECK(!strcmp(E.c[OSB_L].label, "L"));   /* Emulator keeps the Vita L */
		/* a custom macro slot still wins over Aerial under it (hit order) */
		OsbCtrl *m = &M.c[OSB_CUSTOM0];
		*m = (OsbCtrl){cxof(&M.c[OSB_AERIAL]) - 50, cyof(&M.c[OSB_AERIAL]) - 50, 100, 100, 1, OSB_BIT_L, "M1", 1.0f};
		CHECK(osb_hit(&M, cxof(m), cyof(m)) == OSB_CUSTOM0);
	}
	/* (Senran v108) camera swipe full-screen by default, legacy right-side
	 * boxed area as the saved-choice option. Grid over a 2400x1080 window:
	 * every free landing point routes to camera in FULL (all touch modes,
	 * buttons shown or hidden), except the Mobile floating joystick's zone
	 * while it has no finger; a button hit always wins. */
	{
		CHECK(osb_camera_area_parse("full") == OSB_CAM_AREA_FULL);
		CHECK(osb_camera_area_parse("right") == OSB_CAM_AREA_RIGHT);
		CHECK(osb_camera_area_parse(0) == OSB_CAM_AREA_FULL && osb_camera_area_parse("") == OSB_CAM_AREA_FULL);
		CHECK(osb_camera_area_parse("junk") == OSB_CAM_AREA_FULL);
		CHECK(!strcmp(osb_camera_area_name(OSB_CAM_AREA_FULL), "full"));
		CHECK(!strcmp(osb_camera_area_name(OSB_CAM_AREA_RIGHT), "right"));
		const float W = 2400.0f, H = 1080.0f;
		for (int mode = 0; mode < 3; mode++)
			for (int shown = 0; shown < 2; shown++)
				for (int gx = 0; gx <= 20; gx++)
					for (int gy = 0; gy <= 10; gy++) {
						const float x = W * gx / 20.0f, y = H * gy / 10.0f;
						const int joy_zone = mode == OSB_TOUCH_MOBILE && shown && x < W * 0.45f && y > H * 0.28f;
						CHECK(osb_finger_route(mode, OSB_CAM_AREA_FULL, shown, -1, 1, x, y, W, H) ==
						      (joy_zone ? OSB_ROUTE_JOYSTICK : OSB_ROUTE_CAMERA));
						/* joystick already held: a second finger anywhere free is camera */
						CHECK(osb_finger_route(mode, OSB_CAM_AREA_FULL, shown, -1, 0, x, y, W, H) == OSB_ROUTE_CAMERA);
					}
		/* button/menu priority over camera and joystick, every mode/area */
		for (int mode = 0; mode < 3; mode++)
			for (int area = 0; area < 2; area++) {
				CHECK(osb_finger_route(mode, area, 1, OSB_SQUARE, 1, 100, 900, W, H) == OSB_ROUTE_BUTTON);
				CHECK(osb_finger_route(mode, area, 1, OSB_MENU, 1, 1200, 1000, W, H) == OSB_ROUTE_BUTTON);
				CHECK(osb_finger_route(mode, area, 1, OSB_FRANTIC, 1, 2000, 500, W, H) == OSB_ROUTE_BUTTON);
			}
		/* Mobile joystick home box still starts the floating joystick */
		CHECK(osb_finger_route(OSB_TOUCH_MOBILE, OSB_CAM_AREA_FULL, 1, OSB_LSTICK, 1, 300, 900, W, H) == OSB_ROUTE_JOYSTICK);
		/* legacy RIGHT: Macro/Mobile camera from the free right side only,
		 * Emulator free drags stay Vita touch (right-stick box only) */
		CHECK(osb_finger_route(OSB_TOUCH_MOBILE, OSB_CAM_AREA_RIGHT, 1, -1, 0, 2000, 500, W, H) == OSB_ROUTE_CAMERA);
		CHECK(osb_finger_route(OSB_TOUCH_MOBILE, OSB_CAM_AREA_RIGHT, 1, -1, 0, 600, 100, W, H) == OSB_ROUTE_NONE);
		CHECK(osb_finger_route(OSB_TOUCH_MACRO, OSB_CAM_AREA_RIGHT, 1, -1, 1, 2000, 100, W, H) == OSB_ROUTE_CAMERA);
		CHECK(osb_finger_route(OSB_TOUCH_MACRO, OSB_CAM_AREA_RIGHT, 1, -1, 1, 600, 100, W, H) == OSB_ROUTE_NONE);
		CHECK(osb_finger_route(OSB_TOUCH_EMULATOR, OSB_CAM_AREA_RIGHT, 1, -1, 1, 2000, 500, W, H) == OSB_ROUTE_NONE);
		CHECK(osb_finger_route(OSB_TOUCH_EMULATOR, OSB_CAM_AREA_FULL, 1, OSB_RSTICK, 1, 2100, 900, W, H) == OSB_ROUTE_BUTTON);
		/* degenerate windows never route */
		CHECK(osb_finger_route(OSB_TOUCH_MOBILE, OSB_CAM_AREA_FULL, 1, -1, 1, 0, 0, 0, H) == OSB_ROUTE_NONE);
		CHECK(osb_finger_route(OSB_TOUCH_MOBILE, OSB_CAM_AREA_FULL, 1, -1, 1, 0, 0, W, 0) == OSB_ROUTE_NONE);
	}

	/* (Senran v109) analog base follow limit, editor scale steps, and the
	 * screenshot Mobile default (fresh/reset only; saved osb_pos/scale are
	 * applied over this by window.c and never written here). */
	{
		CHECK(osb_analog_follow_parse("fixed") == OSB_ANALOG_FIXED);
		CHECK(osb_analog_follow_parse("radius") == OSB_ANALOG_RADIUS);
		CHECK(osb_analog_follow_parse("free") == OSB_ANALOG_FREE);
		CHECK(osb_analog_follow_parse(0) == OSB_ANALOG_FIXED && osb_analog_follow_parse("junk") == OSB_ANALOG_FIXED);
		CHECK(!strcmp(osb_analog_follow_name(OSB_ANALOG_RADIUS), "radius"));
		float bx, by;
		/* fixed: base never leaves the landing point (v108 behaviour) */
		osb_joy_base(OSB_ANALOG_FIXED, 300, 800, 900, 800, 100, 60, &bx, &by);
		CHECK(bx == 300 && by == 800);
		/* inside the ring: no follow in any mode */
		osb_joy_base(OSB_ANALOG_FREE, 300, 800, 340, 820, 100, 60, &bx, &by);
		CHECK(bx == 300 && by == 800);
		/* free: base follows the excess past the ring */
		osb_joy_base(OSB_ANALOG_FREE, 300, 800, 900, 800, 100, 60, &bx, &by);
		CHECK(bx == 800 && by == 800);
		/* radius: follows, but centre stays within 1.5*unit of landing */
		osb_joy_base(OSB_ANALOG_RADIUS, 300, 800, 900, 800, 100, 60, &bx, &by);
		CHECK(bx == 390 && by == 800);
		osb_joy_base(OSB_ANALOG_RADIUS, 300, 800, 460, 800, 100, 60, &bx, &by);
		CHECK(bx == 360 && by == 800);   /* excess 60 < limit 90 */
		/* v110 regression (video bug): a mode picked in settings must
		 * govern the NEXT touch. Simulate landings: parse the persisted
		 * string fresh per landing (window.c snapshot), drag far, and
		 * check the base invariant for each mode in sequence, incl.
		 * switching Bebas -> Tetap between touches. */
		{
			const char *seq[4] = {"free", "fixed", "radius", "fixed"};
			for (int k = 0; k < 4; k++) {
				const int mode = osb_analog_follow_parse(seq[k]);
				float bx2 = 300, by2 = 800;
				for (int step = 0; step <= 10; step++) {
					const float fx = 300 + step * 90.0f, fy = 800 - step * 40.0f;
					osb_joy_base(mode, 300, 800, fx, fy, 100, 60, &bx2, &by2);
					const float dd = sqrtf((bx2 - 300) * (bx2 - 300) + (by2 - 800) * (by2 - 800));
					if (mode == OSB_ANALOG_FIXED) CHECK(bx2 == 300 && by2 == 800);
					if (mode == OSB_ANALOG_RADIUS) CHECK(dd <= 90.01f);
					if (mode == OSB_ANALOG_FREE && step == 10) CHECK(dd > 500.0f);
				}
			}
			/* knob-only in fixed: stick value still deflects fully */
			OsbCtrl jc = {200, 700, 200, 200, 1, 0, "", 1.0f};
			unsigned char sx, sy; osb_stick_ex(&jc, 900, 800, 1.0f, 0.0f, &sx, &sy);
			CHECK(sx > 240 && sy > 120 && sy < 136);
		}
		/* editor size steps: 5% steps, 50..200% clamp */
		CHECK(osb_editor_scale_step(1.0f, 1) > 1.049f && osb_editor_scale_step(1.0f, 1) < 1.051f);
		CHECK(osb_editor_scale_step(1.0f, -1) > 0.949f && osb_editor_scale_step(1.0f, -1) < 0.951f);
		CHECK(osb_editor_scale_step(2.0f, 1) == 2.0f && osb_editor_scale_step(0.5f, -1) == 0.5f);
		CHECK(osb_editor_scale_step(0.0f, 1) > 1.049f);   /* unset = 100% */
		/* screenshot default centres (2400x1080), within a button radius */
		OsbLayout M; osb_layout_ex(&M, 2400, 1080, 1.0f, 1, OSB_LAYOUT_MOBILE);
		const struct { int id; float fx, fy; } want[] = {
			{OSB_DPAD, 0.051f, 0.325f}, {OSB_LSTICK, 0.062f, 0.695f},
			{OSB_AERIAL, 0.644f, 0.778f}, {OSB_NA1, 0.720f, 0.687f},
			{OSB_SQUARE, 0.832f, 0.727f}, {OSB_TRIANGLE, 0.732f, 0.847f},
			{OSB_NA2, 0.760f, 0.550f}, {OSB_NA3, 0.832f, 0.478f},
			{OSB_FRANTIC, 0.875f, 0.337f}, {OSB_R, 0.953f, 0.075f},
			{OSB_LOCKON, 0.928f, 0.367f}, {OSB_L, 0.900f, 0.492f},
			{OSB_CROSS, 0.943f, 0.652f}, {OSB_CIRCLE, 0.942f, 0.843f}};
		for (unsigned i = 0; i < sizeof want / sizeof *want; i++) {
			OsbCtrl *c = &M.c[want[i].id];
			CHECK(c->w > 0);
			float dx = cxof(c) - want[i].fx * 2400.0f, dy = cyof(c) - want[i].fy * 1080.0f;
			if (dx * dx + dy * dy > 60.0f * 60.0f) { printf("  mobile default %d centre off by %.0f,%.0f\n", want[i].id, dx, dy); CHECK(0); }
			CHECK(osb_hit(&M, cxof(c), cyof(c)) == want[i].id);
		}
		/* Attack is the big button; Select/menu/Start bottom-centre */
		CHECK(M.c[OSB_SQUARE].w > M.c[OSB_CROSS].w);
		CHECK(cxof(&M.c[OSB_MENU]) > 1000 && cxof(&M.c[OSB_MENU]) < 1400 && cyof(&M.c[OSB_MENU]) > 900);
	}
	/* (Senran v123) macro step delay: Frantic R -> Triangle, Aerial
	 * R -> Circle, default 300 ms; tap completes, held keeps both,
	 * 0 = simultaneous (old), snapshot + cancel + re-press restart. */
	{
		CHECK(OSB_MACRO_DELAY_DEFAULT_MS == 300);
		CHECK(osb_macro_delay_parse(0) == 300 && osb_macro_delay_parse("") == 300);
		CHECK(osb_macro_delay_parse("junk") == 300 && osb_macro_delay_parse("300") == 300);
		CHECK(osb_macro_delay_parse("0") == 0 && osb_macro_delay_parse("-50") == 0);
		CHECK(osb_macro_delay_parse("1000") == 1000 && osb_macro_delay_parse("5000") == 1000);
		int edge = -1;
		/* held Frantic at the default: R only until 300, then R+Triangle */
		OsbMacroSeq f = {0};
		CHECK(osb_macro_seq_bits(&f, 1, 1000, 300, OSB_BIT_R, OSB_BIT_TRIANGLE, &edge) == OSB_BIT_R && edge == 1);
		CHECK(osb_macro_seq_bits(&f, 1, 1299, 300, OSB_BIT_R, OSB_BIT_TRIANGLE, &edge) == OSB_BIT_R && edge == 0);
		CHECK(osb_macro_seq_bits(&f, 1, 1300, 300, OSB_BIT_R, OSB_BIT_TRIANGLE, &edge) == (OSB_BIT_R | OSB_BIT_TRIANGLE) && edge == 2);
		CHECK(osb_macro_seq_bits(&f, 1, 5000, 300, OSB_BIT_R, OSB_BIT_TRIANGLE, &edge) == (OSB_BIT_R | OSB_BIT_TRIANGLE) && edge == 0);
		CHECK(osb_macro_seq_bits(&f, 0, 5100, 300, OSB_BIT_R, OSB_BIT_TRIANGLE, &edge) == 0 && !f.active);
		/* tap Aerial: lift at +50, step 2 still fires at +300, held 150 */
		OsbMacroSeq a = {0};
		CHECK(osb_macro_seq_bits(&a, 1, 0, 300, OSB_BIT_R, OSB_BIT_CIRCLE, &edge) == OSB_BIT_R && edge == 1);
		CHECK(osb_macro_seq_bits(&a, 0, 50, 300, OSB_BIT_R, OSB_BIT_CIRCLE, &edge) == OSB_BIT_R && edge == 0);
		CHECK(osb_macro_seq_bits(&a, 0, 299, 300, OSB_BIT_R, OSB_BIT_CIRCLE, &edge) == OSB_BIT_R);
		CHECK(osb_macro_seq_bits(&a, 0, 300, 300, OSB_BIT_R, OSB_BIT_CIRCLE, &edge) == (OSB_BIT_R | OSB_BIT_CIRCLE) && edge == 2);
		CHECK(osb_macro_seq_bits(&a, 0, 449, 300, OSB_BIT_R, OSB_BIT_CIRCLE, &edge) == (OSB_BIT_R | OSB_BIT_CIRCLE));
		CHECK(osb_macro_seq_bits(&a, 0, 450, 300, OSB_BIT_R, OSB_BIT_CIRCLE, &edge) == 0 && !a.active);
		/* delay 0 = old simultaneous press, tap still held 150 ms */
		OsbMacroSeq z = {0};
		CHECK(osb_macro_seq_bits(&z, 1, 100, 0, OSB_BIT_R, OSB_BIT_TRIANGLE, &edge) == (OSB_BIT_R | OSB_BIT_TRIANGLE) && edge == 1);
		CHECK(osb_macro_seq_bits(&z, 0, 249, 0, OSB_BIT_R, OSB_BIT_TRIANGLE, &edge) == (OSB_BIT_R | OSB_BIT_TRIANGLE));
		CHECK(osb_macro_seq_bits(&z, 0, 250, 0, OSB_BIT_R, OSB_BIT_TRIANGLE, &edge) == 0);
		/* snapshot: changing the setting mid-sequence moves nothing */
		OsbMacroSeq s = {0};
		CHECK(osb_macro_seq_bits(&s, 1, 0, 300, OSB_BIT_R, OSB_BIT_CIRCLE, 0) == OSB_BIT_R);
		CHECK(osb_macro_seq_bits(&s, 1, 100, 0, OSB_BIT_R, OSB_BIT_CIRCLE, 0) == OSB_BIT_R);
		CHECK(osb_macro_seq_bits(&s, 1, 300, 1000, OSB_BIT_R, OSB_BIT_CIRCLE, 0) == (OSB_BIT_R | OSB_BIT_CIRCLE));
		/* re-press during a tap sequence restarts from step 1 */
		OsbMacroSeq r = {0};
		osb_macro_seq_bits(&r, 1, 0, 300, OSB_BIT_R, OSB_BIT_TRIANGLE, 0);
		osb_macro_seq_bits(&r, 0, 50, 300, OSB_BIT_R, OSB_BIT_TRIANGLE, 0);
		CHECK(osb_macro_seq_bits(&r, 1, 200, 300, OSB_BIT_R, OSB_BIT_TRIANGLE, &edge) == OSB_BIT_R && edge == 1);
		CHECK(osb_macro_seq_bits(&r, 1, 499, 300, OSB_BIT_R, OSB_BIT_TRIANGLE, 0) == OSB_BIT_R);
		CHECK(osb_macro_seq_bits(&r, 1, 500, 300, OSB_BIT_R, OSB_BIT_TRIANGLE, &edge) == (OSB_BIT_R | OSB_BIT_TRIANGLE) && edge == 2);
		/* cancel (menu/dialog/controller): nothing fires afterwards */
		osb_macro_seq_cancel(&r);
		CHECK(osb_macro_seq_bits(&r, 0, 10000, 300, OSB_BIT_R, OSB_BIT_TRIANGLE, &edge) == 0 && edge == 0);
		/* idle sequence presses nothing; layout bits unchanged */
		OsbMacroSeq idle = {0};
		CHECK(osb_macro_seq_bits(&idle, 0, 12345, 300, OSB_BIT_R, OSB_BIT_CIRCLE, &edge) == 0 && edge == 0);
		OsbLayout M; osb_layout_ex(&M, 2400, 1080, 1.0f, 1, OSB_LAYOUT_MOBILE);
		CHECK(M.c[OSB_FRANTIC].bit == (OSB_BIT_R | OSB_BIT_TRIANGLE));
		CHECK(M.c[OSB_AERIAL].bit == (OSB_BIT_R | OSB_BIT_CIRCLE));
	}
	printf("touch_controls: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
