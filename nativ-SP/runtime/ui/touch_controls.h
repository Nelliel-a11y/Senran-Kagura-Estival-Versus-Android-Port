/*
 * touch_controls.h - on-screen buttons for playing by touch alone (UI-01n): where they sit, what a finger on them presses,
 * and when they show. One layout for window.c (which turns fingers into the Vita's buttons and sticks) and overlay.cpp
 * (which draws them), both from the window's size in points, so a finger always presses what is drawn under it.
 *
 * Layout (landscape, the Vita's own arrangement): L and R in the top corners; the D-pad on the left above the left stick;
 * the face buttons on the right above the right stick; Select and Start at the bottom centre, with a menu button on Android.
 * The unit is a fraction of the
 * window's short side (times "osb_size"), never under 44 points (a finger's target), and capped so the columns fit the
 * height. Fingers that land elsewhere stay the Vita's front touch screen.
 *
 * Setting "osb": "auto" (default: they show once a finger touches the screen while no controller is connected, and hide
 * when a controller or the keyboard is used -- a Steam Deck or a laptop with a pad never brings them up by a touch: UI-02e,
 * the owner's Deck report), "on" (always), "off" (never).
 * (Senran v12) "osb_alpha" (0.05..1, default 1) scales every drawn alpha; "osb_layout_preset" is "standard" (the
 * layout above, exactly), "compact" (tighter to the edges and to each other) or "wide" (inset from the sides, clear of
 * a phone's notch / rounded corners, with more air between the rows); "osb_vibrate" (default off) ticks the vibrator
 * when a button control is newly pressed. The sticks take the same stick_l/r_sens + stick_l/r_dead as a controller's.
 * Plain C, header-only: runtime/tests/touch_controls_test.c checks it.
 */
#ifndef RECOMP_TOUCH_CONTROLS_H
#define RECOMP_TOUCH_CONTROLS_H

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the Vita's button bits (sceCtrl's SCE_CTRL_*: hardware values, the same as window.c's) */
enum { OSB_BIT_SELECT = 0x1, OSB_BIT_START = 0x8, OSB_BIT_UP = 0x10, OSB_BIT_RIGHT = 0x20, OSB_BIT_DOWN = 0x40, OSB_BIT_LEFT = 0x80,
       OSB_BIT_L = 0x100, OSB_BIT_R = 0x200, OSB_BIT_TRIANGLE = 0x1000, OSB_BIT_CIRCLE = 0x2000, OSB_BIT_CROSS = 0x4000, OSB_BIT_SQUARE = 0x8000 };

enum { OSB_DPAD, OSB_TRIANGLE, OSB_CIRCLE, OSB_CROSS, OSB_SQUARE, OSB_L, OSB_R, OSB_SELECT, OSB_START, OSB_LSTICK, OSB_RSTICK, OSB_MENU, OSB_LOCKON, OSB_LIMIT, OSB_NA1, OSB_NA2, OSB_NA3,
       OSB_CUSTOM0, OSB_CUSTOM1, OSB_CUSTOM2, OSB_CUSTOM3, OSB_CUSTOM4, OSB_CUSTOM5, OSB_CUSTOM6, OSB_CUSTOM7, OSB_CAMERA, OSB_AERIAL, OSB_FRANTIC, OSB_N };   /* v51: camera swipe area as a control (Macro/Mobile): pos/scale/alpha/label like any button; not a pressable button (osb_hit excludes it) */   /* Senran v39 Macro: Lock-on (D-pad up), Limit Break (D-pad down), NA1/2/3 = L+Square/Triangle/Circle in one sample; v44: 8 user macro slots (bits/label/pos/scale per mode, window.c activates them; layout leaves them hidden); v86: OSB_AERIAL appended after OSB_CAMERA (index 26, OSB_N 27, so every saved index/name before it is unchanged) = R+Circle in one sample, Macro/Mobile only, labelled Skill 1/Skill 2/Secret for NA1/2/3 there (Emulator keeps the Vita layout, NA/Aerial hidden) */
enum { OSB_CUSTOM_N = 8 };
enum { OSB_OFF, OSB_AUTO, OSB_ON };
enum { OSB_LAYOUT_STANDARD, OSB_LAYOUT_COMPACT, OSB_LAYOUT_WIDE, OSB_LAYOUT_MACRO, OSB_LAYOUT_MOBILE };   /* (v12) "osb_layout_preset"; Senran v41 Mobile */
enum { OSB_TOUCH_EMULATOR, OSB_TOUCH_MACRO, OSB_TOUCH_MOBILE };   /* "osb_touch_mode" */
#ifdef __ANDROID__
enum { OSB_PLATFORM_MENU = 1 };
#else
enum { OSB_PLATFORM_MENU = 0 };
#endif

typedef struct {
	float x, y, w, h;   /* the box, window points */
	int round;          /* drawn and hit as a circle (the box's inscribed one) */
	unsigned bit;       /* the guest button it presses (0 for directional controls and the host menu) */
	const char *label;  /* Latin-1 */
	float alpha;        /* v86: per-button opacity multiplier (osb_alpha_<mode>_<name>), filled by window_osb_apply_custom from its settings cache; 0 in a bare layout = unset, drawn as 1 */
	int disabled;       /* vc200 per-button on/off (osb_on_<mode>_<name>=0): box kept so editor/settings can re-enable it, but gameplay draw + hit skip it; 0 = on (every default) */
} OsbCtrl;
typedef struct { OsbCtrl c[OSB_N]; float unit; int preset; } OsbLayout;

static inline float osb_minf(float a, float b) { return a < b ? a : b; }
static inline float osb_maxf(float a, float b) { return a > b ? a : b; }

/* the layout for a window of w x h points; size: "osb_size" (0.75..1.5, 1 the default); preset: OSB_LAYOUT_*
 * (v12). One function for drawing (overlay.cpp) and hit-testing (window.c), so a finger always presses what is
 * drawn under it, whichever preset is chosen. STANDARD is the original layout, coordinate for coordinate;
 * COMPACT pulls the columns to the edges and the rows together; WIDE insets the columns from the sides (clear
 * of a notch / rounded corner in landscape) and spreads the rows. The unit cap below is the standard layout's,
 * and both other presets fit inside it (wide needs 2*0.55 + 0.7 + 7 = 8.8 units of height, under the 9 cap, and
 * its side inset still leaves the centre buttons clear at the 14-unit width cap). */
static inline void osb_layout_ex(OsbLayout *L, float w, float h, float size, int menu, int preset) {
	if (!(size >= 0.75f)) size = size > 0 ? 0.75f : 1.0f;
	if (size > 1.5f) size = 1.5f;
	float u = osb_minf(w, h) * 0.085f * size;
	u = osb_maxf(u, 44.0f);
	u = osb_minf(u, osb_minf(h / 9.0f, w / 14.0f));   /* the columns fit: margin, L, gap, D-pad (3), gap, stick (3), margin */
	/* side inset, top/bottom margin, the gap between a stick and the D-pad / face row above it */
	const float mx = u * (preset == OSB_LAYOUT_COMPACT ? 0.15f : preset == OSB_LAYOUT_WIDE ? 1.1f : 0.4f);
	const float my = u * (preset == OSB_LAYOUT_COMPACT ? 0.15f : preset == OSB_LAYOUT_WIDE ? 0.55f : 0.4f);
	const float rg = u * (preset == OSB_LAYOUT_COMPACT ? 0.25f : preset == OSB_LAYOUT_WIDE ? 0.7f : 0.5f);
	memset(L, 0, sizeof *L);
	L->unit = u; L->preset = preset;
	OsbCtrl *c = L->c;
	c[OSB_L] = (OsbCtrl){mx, my, 2.0f * u, u, 0, OSB_BIT_L, "L", 1.0f};
	c[OSB_R] = (OsbCtrl){w - mx - 2.0f * u, my, 2.0f * u, u, 0, OSB_BIT_R, "R", 1.0f};
	/* the sticks: bottom corners, 3 units across */
	c[OSB_LSTICK] = (OsbCtrl){mx, h - my - 3.0f * u, 3.0f * u, 3.0f * u, 1, 0, "", 1.0f};
	c[OSB_RSTICK] = (OsbCtrl){w - mx - 3.0f * u, h - my - 3.0f * u, 3.0f * u, 3.0f * u, 1, 0, "", 1.0f};
	/* the D-pad and the face buttons above them, rg apart */
	const float cy = h - my - 3.0f * u - rg - 1.5f * u;
	c[OSB_DPAD] = (OsbCtrl){mx, cy - 1.5f * u, 3.0f * u, 3.0f * u, 0, 0, "", 1.0f};
	const float fx = w - mx - 1.5f * u;   /* the face diamond's centre */
	c[OSB_TRIANGLE] = (OsbCtrl){fx - 0.5f * u, cy - 1.5f * u, u, u, 1, OSB_BIT_TRIANGLE, "Triangle", 1.0f};
	c[OSB_CROSS]    = (OsbCtrl){fx - 0.5f * u, cy + 0.5f * u, u, u, 1, OSB_BIT_CROSS, "Cross", 1.0f};
	c[OSB_SQUARE]   = (OsbCtrl){fx - 1.5f * u, cy - 0.5f * u, u, u, 1, OSB_BIT_SQUARE, "Square", 1.0f};
	c[OSB_CIRCLE]   = (OsbCtrl){fx + 0.5f * u, cy - 0.5f * u, u, u, 1, OSB_BIT_CIRCLE, "Circle", 1.0f};
	if (preset == OSB_LAYOUT_MACRO) {   /* Senran v39 Macro (Nelliel's layout): L Tenshin top-left, Lock-on/Limit Break under it,
		 * R Block top-right, purple NA1/2/3 down the right edge, big Square combo bottom-right with Triangle/Circle/X
		 * around it, left stick bottom-left; no D-pad/right stick (camera by swipe, window.c). Select/Start/Menu below stay. */
		c[OSB_DPAD] = (OsbCtrl){0, 0, 0, 0, 0, 0, "", 1.0f};
		c[OSB_RSTICK] = (OsbCtrl){0, 0, 0, 0, 1, 0, "", 1.0f};
		c[OSB_LOCKON] = (OsbCtrl){mx, my + 1.35f * u, 2.3f * u, 0.85f * u, 0, OSB_BIT_UP, "Lock-on", 1.0f};
		c[OSB_LIMIT] = (OsbCtrl){mx, my + 2.4f * u, 2.3f * u, 0.85f * u, 0, OSB_BIT_DOWN, "Limit Break", 1.0f};
		const float na_x = w - mx - 0.9f * u;
		c[OSB_NA1] = (OsbCtrl){na_x, my + 1.35f * u, 0.9f * u, 0.9f * u, 1, OSB_BIT_L | OSB_BIT_SQUARE, "Skill 1", 1.0f};
		c[OSB_NA2] = (OsbCtrl){na_x, my + 2.45f * u, 0.9f * u, 0.9f * u, 1, OSB_BIT_L | OSB_BIT_TRIANGLE, "Skill 2", 1.0f};
		c[OSB_NA3] = (OsbCtrl){na_x, my + 3.55f * u, 0.9f * u, 0.9f * u, 1, OSB_BIT_L | OSB_BIT_CIRCLE, "Secret", 1.0f};
		c[OSB_AERIAL] = (OsbCtrl){na_x, my + 4.65f * u, 0.9f * u, 0.9f * u, 1, OSB_BIT_R | OSB_BIT_CIRCLE, "Aerial", 1.0f};   /* v86: below Secret, same column/size; centre 1.1u under Secret (0.2u clear), clear of Circle/Square below at every unit cap */
		c[OSB_FRANTIC] = (OsbCtrl){na_x - 1.1f * u, my + 4.65f * u, 0.9f * u, 0.9f * u, 1, OSB_BIT_R | OSB_BIT_TRIANGLE, "Frantic", 1.0f};   /* v107: R+Triangle, left of Aerial same row/size */
		c[OSB_SQUARE] = (OsbCtrl){w - mx - 1.7f * u, h - my - 1.7f * u, 1.7f * u, 1.7f * u, 1, OSB_BIT_SQUARE, "Attack", 1.0f};
		c[OSB_TRIANGLE] = (OsbCtrl){w - mx - 3.1f * u, h - my - 2.5f * u, 1.15f * u, 1.15f * u, 1, OSB_BIT_TRIANGLE, "Heavy", 1.0f};
		c[OSB_CIRCLE] = (OsbCtrl){w - mx - 1.95f * u, h - my - 3.15f * u, 1.15f * u, 1.15f * u, 1, OSB_BIT_CIRCLE, "Dash", 1.0f};
		c[OSB_CROSS] = (OsbCtrl){w - mx - 3.25f * u, h - my - 1.25f * u, 1.15f * u, 1.15f * u, 1, OSB_BIT_CROSS, "Jump", 1.0f};
		c[OSB_L].label = "Tenshin";   /* v87: same L box/bit, renamed from Shinobi (Mobile label too) */
	}
	if (preset == OSB_LAYOUT_MOBILE) {   /* Senran v109 Mobile default = Nelliel's 2026-12-17 screenshot
		 * (fresh/reset only: saved osb_pos/scale/label/macro/alpha keys are applied
		 * over this by window_osb_apply_custom and are never overwritten): D-pad
		 * top-left, floating analog bottom-left, Select/menu/Start bottom-centre
		 * (below), Aerial/Skill 1/Heavy/Attack/Skill 2/Secret/Frantic in the
		 * right-lower/centre arc, Block/Lock/Tenshin/Jump/Dash down the right
		 * edge. Centres are the screenshot's window fractions; sizes in units. */
		#define MOB(c_, fx, fy, sz, bit_, lab_) c[c_] = (OsbCtrl){(fx) * w - (sz) * u * 0.5f, (fy) * h - (sz) * u * 0.5f, (sz) * u, (sz) * u, 1, bit_, lab_, 1.0f}
		MOB(OSB_LSTICK, 0.062f, 0.695f, 3.6f, 0, "");
		if (c[OSB_LSTICK].x < 0) c[OSB_LSTICK].x = 0;   /* ring fully on-screen (screenshot centre would clip at 2400x1080) */
		c[OSB_DPAD] = (OsbCtrl){0.051f * w - 1.15f * u, 0.325f * h - 1.15f * u, 2.3f * u, 2.3f * u, 0, 0, "", 1.0f};
		c[OSB_RSTICK] = (OsbCtrl){0, 0, 0, 0, 1, 0, "", 1.0f};
		/* v197 (Nelliel): no Limit in the Mobile default (fresh/reset);
		 * the control, its D-pad-down bit and name stay, and a saved
		 * custom Limit (osb_pos/osb_scale_mobile_limit) is
		 * restored over this hidden box by window_osb_apply_custom via
		 * osb_mobile_limit_restore below -- saved layouts keep it,
		 * Macro's Limit Break is untouched. */
		c[OSB_LIMIT] = (OsbCtrl){mx, my, 0, 0, 0, OSB_BIT_DOWN, "Limit", 1.0f};
		MOB(OSB_R, 0.953f, 0.075f, 1.5f, OSB_BIT_R, "Block");
		MOB(OSB_SQUARE, 0.832f, 0.727f, 2.35f, OSB_BIT_SQUARE, "Attack");
		MOB(OSB_CROSS, 0.943f, 0.652f, 1.55f, OSB_BIT_CROSS, "Jump");
		MOB(OSB_CIRCLE, 0.942f, 0.843f, 1.55f, OSB_BIT_CIRCLE, "Dash");
		MOB(OSB_TRIANGLE, 0.732f, 0.847f, 1.4f, OSB_BIT_TRIANGLE, "Heavy");
		MOB(OSB_NA1, 0.720f, 0.687f, 1.25f, OSB_BIT_L | OSB_BIT_SQUARE, "Skill 1");
		MOB(OSB_NA2, 0.760f, 0.550f, 1.25f, OSB_BIT_L | OSB_BIT_TRIANGLE, "Skill 2");
		MOB(OSB_NA3, 0.832f, 0.478f, 1.25f, OSB_BIT_L | OSB_BIT_CIRCLE, "Secret");
		MOB(OSB_AERIAL, 0.644f, 0.778f, 1.25f, OSB_BIT_R | OSB_BIT_CIRCLE, "Aerial");
		MOB(OSB_FRANTIC, 0.875f, 0.337f, 1.35f, OSB_BIT_R | OSB_BIT_TRIANGLE, "Frantic");
		MOB(OSB_L, 0.900f, 0.492f, 1.35f, OSB_BIT_L, "Tenshin");
		MOB(OSB_LOCKON, 0.928f, 0.367f, 0.95f, OSB_BIT_UP, "Lock");
		#undef MOB
	}
	/* Select and Start keep their vertical centre when the host menu is between them. */
	const float cx = w * 0.5f, sy = h - my - 0.8f * u, gap = (menu ? 0.62f : 0.1f) * u;
	c[OSB_SELECT] = (OsbCtrl){cx - gap - 2.0f * u, sy, 2.0f * u, 0.8f * u, 0, OSB_BIT_SELECT, "Select", 1.0f};
	c[OSB_START]  = (OsbCtrl){cx + gap, sy, 2.0f * u, 0.8f * u, 0, OSB_BIT_START, "Start", 1.0f};
	if (menu) {
		const float r = 0.46f * u;
		c[OSB_MENU] = (OsbCtrl){cx - r, sy + 0.4f * u - r, 2.0f * r, 2.0f * r, 1, 0, "", 1.0f};
	}
	/* v44 custom macro slots: hidden here (w=0); window_osb_apply_custom gives an active
	 * slot (osb_macro_<mode>_customN bits != 0) its default box, bits and label override. */
	{ static const char *const mlab[OSB_CUSTOM_N] = {"M1","M2","M3","M4","M5","M6","M7","M8"};
	  for (int i = 0; i < OSB_CUSTOM_N; i++) c[OSB_CUSTOM0 + i] = (OsbCtrl){0, 0, 0, 0, 1, 0, mlab[i], 1.0f}; }
	/* Senran v108: no camera box is drawn or dragged (the v51 custom area
	 * stays retired); camera routing is osb_finger_route() above. Saved
	 * osb_*_camera keys are preserved in the settings file, unused. */
	c[OSB_CAMERA] = (OsbCtrl){0, 0, 0, 0, 0, 0, "Camera", 1.0f};
	if (preset != OSB_LAYOUT_MACRO && preset != OSB_LAYOUT_MOBILE) { c[OSB_AERIAL] = (OsbCtrl){0, 0, 0, 0, 1, 0, "Aerial", 1.0f}; c[OSB_FRANTIC] = (OsbCtrl){0, 0, 0, 0, 1, 0, "Frantic", 1.0f}; }   /* v86/v107: Emulator keeps the Vita layout only */
}

/* the standard layout (the original entry point: tests and callers with no preset) */
static inline void osb_layout(OsbLayout *L, float w, float h, float size, int menu) { osb_layout_ex(L, w, h, size, menu, OSB_LAYOUT_STANDARD); }

/* the "osb_layout_preset" setting's value (anything unknown: standard, the default) */
static inline int osb_layout_preset_parse(const char *s) {
	if (s && !strcmp(s, "compact")) return OSB_LAYOUT_COMPACT;
	if (s && !strcmp(s, "wide")) return OSB_LAYOUT_WIDE;
	if (s && !strcmp(s, "macro")) return OSB_LAYOUT_MACRO;
	if (s && !strcmp(s, "mobile")) return OSB_LAYOUT_MOBILE;
	return OSB_LAYOUT_STANDARD;
}
static inline const char *osb_layout_preset_name(int preset) {
	return preset == OSB_LAYOUT_COMPACT ? "compact" : preset == OSB_LAYOUT_WIDE ? "wide" : preset == OSB_LAYOUT_MACRO ? "macro" : preset == OSB_LAYOUT_MOBILE ? "mobile" : "standard";
}

/* v197: does a saved Mobile Limit count as the player's own custom
 * layout (so it stays), vs the fresh/reset default (no Limit button)?
 * Explicit Limit placement only: a saved centre or a non-default
 * scale -- exactly the keys the layout editor's Reset clears, so
 * fresh and editor-reset both have no Limit, while a saved layout
 * that placed/resized Limit keeps it. Other buttons' saved positions
 * do not resurrect it, so customising a fresh layout never brings
 * Limit back; a custom label/opacity alone does not either (those
 * keys stay in the settings file, untouched, like every button's).
 * fx/fy < 0 = no saved centre (window.c's cache), scale is the
 * parsed value (1 = default). */
static inline int osb_limit_saved_custom(double fx, double fy, float scale) {
	return (fx >= 0 && fx <= 1 && fy >= 0 && fy <= 1) || scale != 1.0f;
}
/* Restore the pre-v197 Mobile Limit box (top-left, 1.7x0.75 units) on a
 * Mobile layout whose default hides it, when the saved-custom test
 * above passes; the caller then applies the saved label/scale/centre/
 * opacity over it exactly as before. Returns 1 when restored. */
static inline int osb_mobile_limit_restore_ex(OsbLayout *L, double fx, double fy,
					   float scale, int force_on) {
	if (!L || L->preset != OSB_LAYOUT_MOBILE || L->c[OSB_LIMIT].w > 0) return 0;
	if (!force_on && !osb_limit_saved_custom(fx, fy, scale)) return 0;   /* vc200: explicit osb_on_mobile_limit=1 also brings it back */
	const float u = L->unit;
	L->c[OSB_LIMIT] = (OsbCtrl){0.4f * u, 0.4f * u, 1.7f * u, 0.75f * u, 0,
				    OSB_BIT_DOWN, "Limit", 1.0f};
	return 1;
}
static inline int osb_mobile_limit_restore(OsbLayout *L, double fx, double fy,
					   float scale) {
	return osb_mobile_limit_restore_ex(L, fx, fy, scale, 0);
}

static inline int osb_touch_mode_parse(const char *s) {
	if (s && !strcmp(s, "macro")) return OSB_TOUCH_MACRO;
	if (s && !strcmp(s, "mobile")) return OSB_TOUCH_MOBILE;
	return OSB_TOUCH_EMULATOR;
}
static inline const char *osb_touch_mode_name(int mode) {
	return mode == OSB_TOUCH_MACRO ? "macro" : mode == OSB_TOUCH_MOBILE ? "mobile" : "emulator";
}
/* Senran v108 camera swipe area ("camera_area", Nelliel 2026-12-17: full-screen
 * like J-Stars, not only a boxed area). FULL (default): a free finger -- one that
 * did not land on a button/menu (button priority, osb_hit in window.c) and is
 * not the Mobile floating joystick's finger -- drags the camera anywhere on
 * the screen, in every touch mode, even while the buttons are hidden; a short
 * tap stays a Vita touchscreen tap (window.c's pending threshold). RIGHT is
 * the legacy boxed choice: Macro/Mobile camera only from the free right side,
 * Emulator keeps its right-stick box only (free drags stay Vita touch). The
 * v51 custom camera box keys (osb_pos/scale/alpha/label_*_camera) are left in
 * the settings file untouched; they no longer route touches. */
enum { OSB_CAM_AREA_FULL, OSB_CAM_AREA_RIGHT };
static inline int osb_camera_area_parse(const char *s) {
	if (s && !strcmp(s, "right")) return OSB_CAM_AREA_RIGHT;
	return OSB_CAM_AREA_FULL;   /* "full", unset and junk: the v108 default */
}
static inline const char *osb_camera_area_name(int area) {
	return area == OSB_CAM_AREA_RIGHT ? "right" : "full";
}
/* where a finger that landed at x, y (window points, w x h window) goes.
 * shown: the on-screen buttons show now; hit: osb_hit() at the landing point
 * (-1 free; ignored while hidden); joy_free: the Mobile floating joystick has
 * no finger yet. Priority: button/menu first, then the Mobile floating
 * joystick (its home box, or its home zone left/below the top strip --
 * unchanged from v41), then camera by area. Hidden buttons claim nothing, so
 * FULL camera still works with them off. A second finger in the joystick
 * zone while the joystick is held is a camera finger in FULL. */
enum { OSB_ROUTE_NONE, OSB_ROUTE_BUTTON, OSB_ROUTE_JOYSTICK, OSB_ROUTE_CAMERA };
static inline int osb_finger_route_ex(int touch_mode, int area, int shown, int hit, int joy_free,
                                   float x, float y, float w, float h, int joy_enabled) {
	if (!(w > 0.0f) || !(h > 0.0f)) return OSB_ROUTE_NONE;
	if (shown && touch_mode == OSB_TOUCH_MOBILE && joy_free && joy_enabled &&
	    (hit == OSB_LSTICK || (hit < 0 && x < w * 0.45f && y > h * 0.28f)))
		return OSB_ROUTE_JOYSTICK;   /* vc200: analog off = no floating joystick either; the finger falls through to camera/touch */
	if (shown && hit >= 0) return OSB_ROUTE_BUTTON;
	if (area == OSB_CAM_AREA_RIGHT) {
		if (touch_mode == OSB_TOUCH_EMULATOR) return OSB_ROUTE_NONE;
		return x >= w * 0.45f ? OSB_ROUTE_CAMERA : OSB_ROUTE_NONE;
	}
	return OSB_ROUTE_CAMERA;
}
static inline int osb_finger_route(int touch_mode, int area, int shown, int hit, int joy_free,
                                   float x, float y, float w, float h) {
	return osb_finger_route_ex(touch_mode, area, shown, hit, joy_free, x, y, w, h, 1);
}
/* stable names for custom-position settings keys (osb_pos_<mode>_<name>_x/y, window.c/overlay.cpp) */
static inline const char *osb_ctrl_name(int i) {
	static const char *const names[OSB_N] = {"dpad","triangle","circle","cross","square","l","r","select","start","lstick","rstick","menu","lockon","limit","na1","na2","na3",
	                                         "custom0","custom1","custom2","custom3","custom4","custom5","custom6","custom7","camera","aerial","frantic"};
	return i >= 0 && i < OSB_N ? names[i] : "";
}
/* vc200 per-button on/off: "osb_on_<mode>_<name>" = "1"/"0", saved per
 * mode like pos/scale/alpha. Unset/junk = on (every default on; Mobile
 * Limit stays absent until explicitly turned on or a saved custom
 * layout restores it). Menu/camera are never offered the toggle
 * (menu is the recovery path), so apply_custom ignores their keys. */
static inline void osb_on_key(char *buf, size_t n, int mode, int i) {
	snprintf(buf, n, "osb_on_%s_%s", osb_touch_mode_name(mode), osb_ctrl_name(i));
}
/* -1 unset/junk, 0 off, 1 explicitly on */
static inline int osb_on_parse(const char *s) {
	if (!s || !*s) return -1;
	if (!strcmp(s, "0") || !strcmp(s, "off") || !strcmp(s, "false")) return 0;
	if (!strcmp(s, "1") || !strcmp(s, "on") || !strcmp(s, "true")) return 1;
	return -1;
}
static inline int osb_on_toggleable(int i) { return i >= 0 && i < OSB_N && i != OSB_MENU && i != OSB_CAMERA; }
/* next update "Tulisan tombol": off hides every button's word except
 * Select/Start, whose labels always remain; the layout editor keeps
 * all labels so buttons stay identifiable. */
static inline int osb_label_visible(int labels_on, int editing, int i) {
	return labels_on || editing || i == OSB_SELECT || i == OSB_START;
}
/* selector/editor name: the drawn label, else a readable name for the
 * label-less controls (analog/D-pad) */
static inline const char *osb_ctrl_display_name(const OsbLayout *L, int i) {
	if (i < 0 || i >= OSB_N) return "";
	if (L && L->c[i].label && L->c[i].label[0]) return L->c[i].label;
	switch (i) {
	case OSB_DPAD: return "D-pad";
	case OSB_LSTICK: return "Analog";
	case OSB_RSTICK: return "Analog kanan";
	case OSB_MENU: return "Menu";
	case OSB_LIMIT: return "Limit";
	default: return osb_ctrl_name(i);
	}
}
/* Senran v89: opacity range 5..100% (was 15..100; Nelliel asked lower).
 * Global x per-button, so both at 5% is 0.25% effective -- practically
 * invisible but still touchable; 0% is not offered (menu recovery). */
#define OSB_ALPHA_MIN 0.05f
static inline float osb_alpha_clamp(float a) {
	if (a != a) return 1.0f;
	return a < OSB_ALPHA_MIN ? OSB_ALPHA_MIN : a > 1.0f ? 1.0f : a;
}
/* Parse a saved opacity: empty/junk/NaN = default 1 (the pre-v89 reset wrote
 * "" and settings_float read it as 0 -> clamped to the minimum, so reset
 * gave 15% not 100%; old empty values on the phone must read as default).
 * A valid number (incl. "0") clamps to 5..100%. */
static inline float osb_alpha_parse(const char *s) {
	if (!s || !*s) return 1.0f;
	char *end = 0; double v = strtod(s, &end);
	if (end == s) return 1.0f;
	return osb_alpha_clamp((float)v);
}
/* Edit-positions visibility floor: while dragging, buttons draw at least
 * 35% so a 5% button can be found; gameplay/preview use the slider value. */
static inline float osb_alpha_edit_floor(float ba, int editing) {
	return editing && ba < 0.35f ? 0.35f : ba;
}
/* Senran v49 per-button opacity: "osb_alpha_<mode>_<name>" 0.05..1 (default 1), a multiplier
 * on the global osb_alpha like the per-button size multiplies osb_size, saved per mode
 * (Emulator/Macro/Mobile separately). Drawing only (overlay.cpp); hit-testing is unchanged,
 * so a faint button still presses exactly where it is drawn. */
static inline void osb_alpha_key(char *buf, size_t n, int mode, int i) {
	snprintf(buf, n, "osb_alpha_%s_%s", osb_touch_mode_name(mode), osb_ctrl_name(i));
}
static inline float osb_btn_alpha(float global_alpha, float per_button) {
	return osb_alpha_clamp(global_alpha) * osb_alpha_clamp(per_button);
}
/* Senran v88 drawn-alpha bases (overlay.cpp, light buttons): every layer's
 * alpha byte is its base scaled by osb_btn_alpha (global x per-button), so
 * the slider value is what the eye gets. The v87 grey artwork is opaque in
 * its cell (base 255) and must NOT sit on the v86 light under-fill: the
 * composite over+under*(1-over) made a 50% slider read ~70% and 15% read
 * ~25%. When the grey quad is drawn the under-fill is skipped (the edge
 * ring, pressed tint and label keep their own bases); when the atlas is
 * unavailable the v86 fill/mask/glyph stack draws exactly as before. The
 * D-pad shuriken has no under-fill and no circle body, so its base matches
 * the light fill/lit bases instead of 255, or it reads stronger than every
 * other button at the same slider value. */
enum { OSB_FILL_ALPHA_BASE = 205, OSB_LIT_ALPHA_BASE = 238, OSB_EDGE_ALPHA_BASE = 215,
       OSB_INK_ALPHA_BASE = 250, OSB_GREY_ALPHA_BASE = 255,
       OSB_GREY_IMAGE_ALPHA_BASE = 128,   /* tes vc200 Nelliel: gambar tombol 50% saat setting 100% (128/255 x slider; default slider 50% = efektif 25%), slider custom tetap pengali */
       OSB_DPAD_ALPHA_BASE = OSB_FILL_ALPHA_BASE, OSB_DPAD_LIT_ALPHA_BASE = OSB_LIT_ALPHA_BASE };
static inline int osb_alpha_byte(int base, float btn_alpha) {
	if (base < 0) base = 0;
	if (base > 255) base = 255;
	if (!(btn_alpha > 0.0f)) btn_alpha = 0.0f;
	if (btn_alpha > 1.0f) btn_alpha = 1.0f;
	return (int)(base * btn_alpha + 0.5f);
}
static inline float osb_alpha_composite(float under, float over) {
	return over + under * (1.0f - over);
}
static inline int osb_underfill_drawn(int grey_drawn) { return !grey_drawn; }

static inline int osb_inside(const OsbCtrl *c, float x, float y, float grow) {
	if (c->round) {
		const float r = c->w * 0.5f + grow, dx = x - (c->x + c->w * 0.5f), dy = y - (c->y + c->h * 0.5f);
		return dx * dx + dy * dy <= r * r;
	}
	return x >= c->x - grow && x < c->x + c->w + grow && y >= c->y - grow && y < c->y + c->h + grow;
}

/* the control under a finger at x, y (window points), -1 for none: the face buttons first (they are small; a quarter unit
 * of slack each, not reaching a neighbour), then the rest */
static inline int osb_hit_ex(const OsbLayout *L, float x, float y, int include_disabled) {
	const float grow = L->unit * (L->preset == OSB_LAYOUT_MOBILE ? 0.08f : 0.2f);   /* Mobile cluster is tight: hit slack stays inside the gaps */
	#define OSB_HIT_OK(i) (L->c[i].w > 0 && (include_disabled || !L->c[i].disabled))
	for (int i = OSB_TRIANGLE; i <= OSB_SQUARE; i++) if (OSB_HIT_OK(i) && osb_inside(&L->c[i], x, y, grow)) return i;
	for (int i = OSB_CUSTOM0; i < OSB_CUSTOM0 + OSB_CUSTOM_N; i++) if (OSB_HIT_OK(i) && osb_inside(&L->c[i], x, y, 0)) return i;   /* v44: a macro dragged over a stick/dpad still presses; v86: range by count, not OSB_CAMERA, now that OSB_AERIAL sits after it */
	if (OSB_HIT_OK(OSB_AERIAL) && osb_inside(&L->c[OSB_AERIAL], x, y, 0)) return OSB_AERIAL;   /* v86: explicit, after the custom slots, before the rest */
	if (OSB_HIT_OK(OSB_FRANTIC) && osb_inside(&L->c[OSB_FRANTIC], x, y, 0)) return OSB_FRANTIC;   /* v107: same explicit slot as Aerial */
	for (int i = 0; i < OSB_CUSTOM0; i++) if ((i < OSB_TRIANGLE || i > OSB_SQUARE) && OSB_HIT_OK(i)) if (osb_inside(&L->c[i], x, y, 0)) return i;
	#undef OSB_HIT_OK
	return -1;   /* OSB_CAMERA is a swipe area, never a press: excluded here */
}
static inline int osb_hit(const OsbLayout *L, float x, float y) { return osb_hit_ex(L, x, y, 0); }
/* edit-mode hit: disabled buttons included (ghosted in the editor, tap
 * selects them so they can be turned back on); camera has no box (v108) */
static inline int osb_hit_edit(const OsbLayout *L, float x, float y) {
	return osb_hit_ex(L, x, y, 1);
}

/* the buttons a finger on control i at x, y presses: the D-pad by direction from its centre (eight ways, nothing within a
 * third of a unit of the centre), a button its bit, a stick nothing */
static inline unsigned osb_bits(const OsbLayout *L, int i, float x, float y) {
	if (i < 0 || i >= OSB_N) return 0;
	const OsbCtrl *c = &L->c[i];
	if (c->disabled) return 0;   /* vc200 off: no bits even if a finger was already on it */
	if (i != OSB_DPAD) return c->bit;
	const float dx = x - (c->x + c->w * 0.5f), dy = y - (c->y + c->h * 0.5f);
	if (dx * dx + dy * dy < (L->unit / 3.0f) * (L->unit / 3.0f)) return 0;
	const float a = atan2f(-dy, dx) * 57.29578f;   /* degrees, 0 right, 90 up */
	unsigned b = 0;
	if (a > 22.5f && a < 157.5f) b |= OSB_BIT_UP;
	if (a < -22.5f && a > -157.5f) b |= OSB_BIT_DOWN;
	if (a > -67.5f && a < 67.5f) b |= OSB_BIT_RIGHT;
	if (a > 112.5f || a < -112.5f) b |= OSB_BIT_LEFT;
	return b;
}

/* Senran v123 macro step delay ("macro_step_delay_ms", default 300 = 0,3 s,
 * 0..1000, editable in Controls in-game + launcher): the built-in Frantic
 * and Aerial buttons are two-step macros, not one simultaneous sample --
 * Frantic presses R first and adds Triangle after the delay, Aerial
 * presses R first and adds Circle after the delay (R stays held through
 * step 2). A short tap still completes: step 2 fires at the delay even if
 * the finger already lifted, and is then held OSB_MACRO_STEP2_HOLD_MS so
 * the guest's 30 Hz sampling cannot miss it; a finger still held keeps
 * both bits until it lifts (the old held behaviour, just delayed). Delay
 * 0 = the old simultaneous R+Triangle / R+Circle exactly. The delay is
 * snapshotted at the press edge, so editing the slider mid-sequence does
 * not move a running macro. Custom macro slots keep pressing their whole
 * combination at once (no step order is saved for them). Pure state
 * machine: window.c feeds held/now and logs the step edges. */
enum { OSB_MACRO_DELAY_DEFAULT_MS = 300, OSB_MACRO_DELAY_MAX_MS = 1000,
       OSB_MACRO_STEP2_HOLD_MS = 150 };
static inline int osb_macro_delay_clamp(int ms) {
	return ms < 0 ? 0 : ms > OSB_MACRO_DELAY_MAX_MS ? OSB_MACRO_DELAY_MAX_MS : ms;
}
/* Parse a saved delay: empty/junk/NULL = the 300 ms default (an old reset
 * wrote ""); a valid number (incl. "0") clamps to 0..1000. */
static inline int osb_macro_delay_parse(const char *s) {
	if (!s || !*s) return OSB_MACRO_DELAY_DEFAULT_MS;
	char *end = 0; long v = strtol(s, &end, 10);
	if (end == s) return OSB_MACRO_DELAY_DEFAULT_MS;
	return osb_macro_delay_clamp((int)v);
}
typedef struct {
	unsigned long long start_ms;   /* press edge of the running sequence */
	int delay_ms;                  /* snapshot at that edge */
	int active, held, step2_fired;
} OsbMacroSeq;
/* The bits this sequence presses now. held: a finger is on the button;
 * first/second: the step bits (R, then Triangle/Circle). *edge (may be
 * NULL): 1 on the press edge (step 1 starts), 2 on the call step 2 first
 * fires, else 0 -- window.c's log proof. Re-pressing while a tap sequence
 * is still running restarts it from step 1. */
static inline unsigned osb_macro_seq_bits(OsbMacroSeq *s, int held,
		unsigned long long now_ms, int delay_ms,
		unsigned first, unsigned second, int *edge) {
	if (edge) *edge = 0;
	if (held && !s->held) {
		s->active = 1; s->step2_fired = 0;
		s->start_ms = now_ms;
		s->delay_ms = osb_macro_delay_clamp(delay_ms);
		if (edge) *edge = 1;
	}
	s->held = held != 0;
	if (!s->active) return 0;
	const unsigned long long elapsed = now_ms >= s->start_ms ? now_ms - s->start_ms : 0;
	if (elapsed < (unsigned long long)s->delay_ms) return first;
	if (!s->step2_fired) { s->step2_fired = 1; if (edge && !*edge) *edge = 2; }   /* delay 0: step 2 in the press call itself, edge stays 1 */
	if (held || elapsed < (unsigned long long)s->delay_ms + OSB_MACRO_STEP2_HOLD_MS)
		return first | second;
	s->active = 0;
	return 0;
}
static inline void osb_macro_seq_cancel(OsbMacroSeq *s) {
	s->active = 0; s->held = 0; s->step2_fired = 0;
}

/* a finger at x, y on stick control c: the stick's x, y (0..255, 128 centred), full tilt at the ring's edge (beyond it,
 * the same direction at full tilt) */
static inline void osb_stick(const OsbCtrl *c, float x, float y, unsigned char *sx, unsigned char *sy) {
	const float r = c->w * 0.5f;
	float dx = (x - (c->x + r)) / r, dy = (y - (c->y + r)) / r;
	const float d = sqrtf(dx * dx + dy * dy);
	if (d > 1.0f) { dx /= d; dy /= d; }
	int vx = (int)lroundf(128.0f + dx * 127.5f), vy = (int)lroundf(128.0f + dy * 127.5f);
	*sx = (unsigned char)(vx < 0 ? 0 : vx > 255 ? 255 : vx);
	*sy = (unsigned char)(vy < 0 ? 0 : vy > 255 ? 255 : vy);
}

/* (v12) the same finger through the stick's sensitivity and dead zone (stick_l/r_sens, stick_l/r_dead -- the
 * controller sticks' settings, stick_curve.h's meanings): a radial dead zone (a fraction of full tilt; inside
 * it the stick is centred, beyond it the travel is stretched over the whole range, no jump at its edge), then
 * sens as a gain on the tilt (above 1 full tilt comes sooner, below 1 never quite). sens 1 and dead 0 -- the
 * defaults -- are osb_stick itself, byte for byte. */
static inline void osb_stick_ex(const OsbCtrl *c, float x, float y, float sens, float dead, unsigned char *sx, unsigned char *sy) {
	if (sens == 1.0f && dead <= 0.0f) { osb_stick(c, x, y, sx, sy); return; }
	if (!(dead > 0.0f)) dead = 0.0f;
	if (dead > 0.9f) dead = 0.9f;
	if (!(sens > 0.0f)) sens = 1.0f;
	if (sens > 4.0f) sens = 4.0f;
	const float r = c->w * 0.5f;
	const float dx = (x - (c->x + r)) / r, dy = (y - (c->y + r)) / r;
	const float d = sqrtf(dx * dx + dy * dy);
	if (d <= dead || d == 0.0f) { *sx = 128; *sy = 128; return; }
	const float dc = d > 1.0f ? 1.0f : d;   /* past the ring: full tilt, as osb_stick */
	const float m = ((dc - dead) / (1.0f - dead)) * sens;   /* the new tilt, the direction kept */
	int vx = (int)lroundf(128.0f + dx / d * m * 127.5f), vy = (int)lroundf(128.0f + dy / d * m * 127.5f);
	*sx = (unsigned char)(vx < 0 ? 0 : vx > 255 ? 255 : vx);
	*sy = (unsigned char)(vy < 0 ? 0 : vy > 255 ? 255 : vy);
}

/* (v12) "osb_vibrate": a tick is due when a button control (not a stick: its held bit is masked out) is newly
 * held -- a finger landing on it, or sliding onto another face button -- and the last tick was at least 60 ms
 * ago (a burst of presses is one tick, not a buzz). prev/held: the 1 << OSB_* masks; times in ms, any clock. */
static inline int osb_vibrate_due(unsigned prev_held, unsigned held, unsigned long long last_ms, unsigned long long now_ms) {
	const unsigned buttons = ~((1u << OSB_LSTICK) | (1u << OSB_RSTICK) | (1u << OSB_CAMERA));
	if (!(held & ~prev_held & buttons)) return 0;
	return now_ms - last_ms >= 60;
}

/* Senran v109 analog-base follow limit ("analog_follow", separate from the
 * stick deadzone stick_l_dead, which is unchanged): FIXED (default, v108
 * exact) the base stays where the thumb landed; RADIUS the base follows the
 * finger's excess past the ring but its centre stays within 1.5 units of
 * the landing point; FREE the base follows the excess anywhere (screen
 * clamped by the caller). Pure: window.c feeds landing/finger/ring radius. */
enum { OSB_ANALOG_FIXED, OSB_ANALOG_RADIUS, OSB_ANALOG_FREE };
static inline int osb_analog_follow_parse(const char *s) {
	if (s && !strcmp(s, "radius")) return OSB_ANALOG_RADIUS;
	if (s && !strcmp(s, "free")) return OSB_ANALOG_FREE;
	return OSB_ANALOG_FIXED;
}
static inline const char *osb_analog_follow_name(int m) {
	return m == OSB_ANALOG_RADIUS ? "radius" : m == OSB_ANALOG_FREE ? "free" : "fixed";
}
static inline void osb_joy_base(int mode, float hx, float hy, float fx, float fy,
				float ring_r, float unit, float *bx, float *by) {
	float x = hx, y = hy;
	if (mode != OSB_ANALOG_FIXED && ring_r > 0.0f) {
		float dx = fx - hx, dy = fy - hy;
		const float d = sqrtf(dx * dx + dy * dy);
		if (d > ring_r) { x = hx + dx * (d - ring_r) / d; y = hy + dy * (d - ring_r) / d; }
		if (mode == OSB_ANALOG_RADIUS) {
			const float lim = 1.5f * (unit > 0.0f ? unit : ring_r);
			dx = x - hx; dy = y - hy;
			const float dd = sqrtf(dx * dx + dy * dy);
			if (dd > lim && dd > 0.0f) { x = hx + dx * lim / dd; y = hy + dy * lim / dd; }
		}
	}
	*bx = x; *by = y;
}
/* v109 layout editor size step: - name 100% + in 5% steps, 50..200% (the
 * osb_scale_<mode>_<name> range window_osb_apply_custom already clamps). */
static inline float osb_editor_scale_step(float cur, int dir) {
	if (!(cur >= 0.5f)) cur = cur > 0.0f ? 0.5f : 1.0f;
	if (cur > 2.0f) cur = 2.0f;
	float v = (float)lroundf(cur * 20.0f + (dir > 0 ? 1.0f : dir < 0 ? -1.0f : 0.0f)) / 20.0f;
	return v < 0.5f ? 0.5f : v > 2.0f ? 2.0f : v;
}

/* the "osb" setting's value */
static inline int osb_mode_parse(const char *s) {
	if (s && !strcmp(s, "on")) return OSB_ON;
	if (s && !strcmp(s, "off")) return OSB_OFF;
	return OSB_AUTO;
}

/* shown now: "on" always, "off" never; "auto" while the last thing used was the touch screen (touch_last: 1 a finger
 * landed after the last controller / keyboard input) and no controller is connected (pad: 1 one is) -- a controller in
 * hand plays the game; a touch then is the touch screen, not a reason for buttons on top of the picture */
static inline int osb_visible(int mode, int touch_last, int pad) { return mode == OSB_ON || (mode == OSB_AUTO && touch_last && !pad); }

#endif
