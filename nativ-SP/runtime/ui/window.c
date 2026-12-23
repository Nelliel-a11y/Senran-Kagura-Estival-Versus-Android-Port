/*
 * The host window (SDL3): shows presented frames and turns keyboard and gamepad input into the
 * Vita's controller state. SDL wants the process's main thread, so in windowed mode the game runs
 * on its own thread (window_run) and hands each frame over through a shared buffer. Presentation
 * goes through SDL's GPU API (SDL_GPU): the software backend's frame is uploaded as a sampled
 * texture and blitted to the swapchain. This also stands up the SDL_GPUDevice/SDL_Window that a
 * future RECOMP_GFX=gpu backend (gfx_gpu.c) will render into directly instead of blitting.
 *
 * keys: arrows d-pad, Z cross, X circle, A square, S triangle, Enter start, Backspace select,
 *       Q/W L/R triggers; any SDL gamepad (A/B/X/Y as cross/circle/square/triangle); F1 cycles the
 *       performance overlay off / basic (FPS + frame time) / full (metrics.c); F10 (or a gamepad's
 *       Back+Start held together, or its Guide button) opens/closes the in-game menu (overlay.c*,
 *       Dear ImGui), Escape also closes it -- while it's open every key/mouse/gamepad event above
 *       goes to the menu instead, not the game (see the event loop's own comment on why). The mouse
 *       resting at the window's top edge slides the menu BAR down (overlay.cpp: the same settings,
 *       without pausing; every item shows its hotkey); mouse events always reach ImGui so it can see
 *       that hover, and one it captures (the bar, a menu, the pull tab) is never a touch. Escape
 *       hides the bar. The OS cursor hides after a few seconds still over the picture (overlay.cpp).
 * env:  RECOMP_HEADLESS=1   no window (tests, the checker); RECOMP_SCALE=n window scale (default 1)
 *       RECOMP_RENDER_SCALE=n the GPU backend's internal resolution (1-6, default 1; F2 cycles them: gfx_gpu.c)
 *       RECOMP_OSD=0|1|2    the overlay's level at start-up (default 0: see metrics.c and window_present_gpu's own comment on why the GPU path doesn't default it on)
 *       RECOMP_METRICS=1    one performance line to stderr a second (metrics.c), with or without a window
 *       RECOMP_FRAMEGEN=0|1|150|200 frame generation multiplier x100 (settings "framegen", default 0;
 *                           150=1.5x 30->45, 200=2x 30->60/45->90/60->120, legacy 1=200 at base 30 only;
 *                           env wins, and env=1 also overrides the render-scale>=2 auto-disable below)
 *       RECOMP_PRESENT_MARGIN_US=n present pacing margin vs the refresh period (default -1000: submit at
 *                           period-1ms after the previous, v84 behaviour; A/B for flicker phase)
 *       RECOMP_OSD_DUMP=f   writes the overlay's own bitmap to f once, to check the font (see metrics.c)
 *       RECOMP_OVERLAY_DUMP=f.ppm  headless: renders the in-game menu once, open, over the next
 *                           presented frame, into an offscreen texture, and writes it to f -- so the
 *                           menu can be looked at without a screen (see overlay_dump_maybe below)
 *       RECOMP_OVERLAY_DUMP_UI=menu|menu:<tab>|bar|Game|View|Controls|Help|toast|osb|touch:front|touch:rear|intro[:pad|:touch][@<s>]|quit|layout|savedlg[:yesno][,...]  what that dump
 *                           shows (overlay.h: overlay_render_forced); several, comma-separated, write
 *                           one file each, f_<name>.ppm (':' in a name written as '-')
 *       RECOMP_OVERLAY_DUMP_PAD=ps|xbox|switch  that dump with a virtual controller of that kind attached (the foot's button names)
 *       RECOMP_OVERLAY_DUMP_SIZE=WxH  that dump as in a window of W x H: the frame fitted (dump_fit.h), the menu at W x H
 */
#include <SDL3/SDL.h>
#include "startup_timing.h"   /* v174 milestone frame pertama */
#include "gpulock.h"   /* every SDL submit/fence call below is the locked one: Homebrew SDL 3.4.16's Metal fence race, see that header */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "rt.h"
#include "hle.h"
#include "metrics.h"
#include "settings.h"
#include "thread_place.h" /* Senran v10: window/present on its own big core */
#include "../core/platform_defaults.h"
#include "pad_bind.h"
#include "overlay.h"
#include "audio_pace.h"
#include "audio_splice.h" /* v101 pad splice smoothing (mode 2) */
#include "audio_ring.h" /* v102 Cubeb callback ring */
#include "audio_latency.h" /* v103 Cubeb latency profiles + shortfall fades */
#ifdef RECOMP_CUBEB
#include <cubeb/cubeb.h>
#endif
#include "dump_fit.h"
#include "touch_controls.h"
#include "osb_pad.h"   /* (SAVEDLG-TOUCH) the on-screen buttons as a dialog's controller */
#include "device_pick.h"   /* (UI-02b) the chosen controller by name, else the first */
#include "intro_skip.h"   /* (INTRO-01) which press ends the first-start touch card */
#include "kb_bind.h"
#include "present_grid.h"   /* Senran v91: absolute present slot grid + full-rect snap */   /* (KB-MAP) the keyboard's bindings: the table, Vita3K's default keys */
#include "chain_stats.h"   /* vc215-fix2: acquire wait split (fence/lock/sweep/swap/relock) */
#include "pad_rows.h"   /* (MAP-UI) the controller rows as the menus show them */
#include "stick_curve.h"
#include "frame_rates.h"   /* Senran v90: Native 45 + framegen multiplier matrix (fg_*) */   /* (UI-04b) each stick's sensitivity and dead zone */
#ifdef __ANDROID__
#include <jni.h>   /* panel_refresh_hz: actual display Hz from NativActivity.displayRefreshHz */
#include <SDL3/SDL_system.h>
#endif

enum { SELECT = 0x1, START = 0x8, UP = 0x10, RIGHT = 0x20, DOWN = 0x40, LEFT = 0x80, LTRIG = 0x100, RTRIG = 0x200,
       TRIANGLE = 0x1000, CIRCLE = 0x2000, CROSS = 0x4000, SQUARE = 0x8000,
       /* a PS TV's pad only (window_input_pad2; the handheld's reads never see them): the stick clicks, and its L2/R2 here
        * (0x100/0x200 in its reads, where LTRIG/RTRIG become its L1/R1) */
       L3 = 0x2, R3 = 0x4, L1 = 0x400, R1 = 0x800, PAD_L2 = 0x10000, PAD_R2 = 0x20000 };

void (*window_f9)(void);   /* F9: set by a VERIFY build (verify.c's count window); none otherwise */
void (*window_f6)(void);   /* F6: set by a VERIFY build (verify.c's 60/30 A/B capture); none otherwise */
static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }   /* metrics.c: the window loop's own upload/blit cost */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t *frame;                 /* RGBA, the latest presented frame */
static uint32_t fw, fh, new_frame;
static volatile uint32_t buttons;
static volatile uint8_t sticks[4] = {128, 128, 128, 128};
/* (UI-04b) the pad's own axes as SDL gave them, and each stick's curve (settings stick_l_* / stick_r_*: read with the keys,
 * at start and as the menu closes); a stick's two bytes are made from both its axes (the dead zone is round) */
static int16_t raw_axis[4];
static float stick_sens[2] = {1.0f, 1.0f}, stick_dead[2] = {0.0f, 0.0f};
static float camera_sens = 1.0f;   /* v83/v108: camera swipe only (all touch modes), 100% = v82 exactly */
static void stick_set(int k) {
	uint8_t x, y; stick_curve(raw_axis[2 * k], raw_axis[2 * k + 1], stick_sens[k], stick_dead[k], &x, &y);
	sticks[2 * k] = x; sticks[2 * k + 1] = y;
}
static void stick_reload(void) {
	stick_sens[0] = (float)settings_float("stick_l_sens", 1.0); stick_dead[0] = (float)settings_float("stick_l_dead", 0.0);
	stick_sens[1] = (float)settings_float("stick_r_sens", 1.0); stick_dead[1] = (float)settings_float("stick_r_dead", 0.0);
	{ double cs = settings_float("camera_sens", 100.0); if (cs < 25) cs = 25; if (cs > 300) cs = 300; camera_sens = (float)(cs / 100.0); }
}
static int active;
static int self_paced; static uint64_t last_paced_us;
static const char *present_mode_v = "-";   /* the swapchain's present mode, for the full performance overlay (window_present_mode) */
const char *window_present_mode(void) { return present_mode_v; }   /* a present mode that doesn't wait for vsync: the present loop paces itself */
static volatile int touch_down, touch_x, touch_y;   /* the mouse as the front touch panel (1920x1088) */
/* Gamepad touch -- the agreed scheme (memory: input-touch-mapping-design): the triggers are L and R;
 * the bumpers are touch modifiers. A DS4/DualSense touchpad's fingers touch the front panel finger
 * for finger, or the rear one when RB is held as the finger lands (it stays on that panel until it
 * lifts). Holding LB (front) or RB (rear) on any pad turns the sticks into a cursor on that panel
 * (either one moves it) and Cross into the touch (hold to drag); the game sees both sticks centred meanwhile,
 * and a marker shows where the cursor is (overlay_marks). The right mouse button touches the rear
 * panel as the left one does the front. Panels: front 0..1919 x 0..1087, rear 0..1919 x 108..889
 * (display.c's sceTouchGetPanelInfo). Written by this thread, read by the game's through
 * window_touch_contacts. */
enum { TP_FINGERS = 2, REAR_Y0 = 108, REAR_Y1 = 889 };
static volatile int tp_down[TP_FINGERS], tp_port[TP_FINGERS], tp_x[TP_FINGERS], tp_y[TP_FINGERS];
/* a touchscreen's own fingers (screen_finger): the front panel where each touches the picture, the rear with RB held as it lands */
enum { ST_FINGERS = 6 };
static volatile int st_down[ST_FINGERS], st_port[ST_FINGERS], st_x[ST_FINGERS], st_y[ST_FINGERS]; static SDL_FingerID st_id[ST_FINGERS];
static uint64_t st_down_us[ST_FINGERS], st_release_us[ST_FINGERS];   /* v39: a tap shorter than the game's touch sampling is held 120 ms so sceTouch sees it */
static volatile int cur_mode;              /* 0 off, 1 front (LB held), 2 rear (RB held) */
static volatile int cur_down, cur_x[2] = {960, 960}, cur_y[2] = {544, (REAR_Y0 + REAR_Y1) / 2};
/* Two cursors (two-finger gestures -- Killzone's valves): while a bumper is held, once BOTH sticks have moved the cursor
 * splits in two -- the left stick keeps the first, the right stick steers a second that starts where the first was -- and
 * the press (Cross, L2 or R2) puts both down. Until then either stick moves the one cursor, as before, so one-finger use
 * (menus, drawing) never grows a stray second touch. Reset when the bumper is let go. */
static volatile int cur2_on, cur2_x[2], cur2_y[2];
static int cur_used_l, cur_used_r;
static int cur_cross, cur_trig[2];   /* what holds the cursor touch down: Cross, L2, R2 (cur_down = any of them) */
static int trig_touch[2];            /* this trigger pressed a cursor touch: no L/R to the game until it is let go */
static volatile int mouse_rear_down, mouse_rear_x, mouse_rear_y;
static int lb_held, rb_held, ltrig_on, rtrig_on;   /* the pair that holds the touch cursor; the pair that is L and R (pad_second, pad_main) */
static int ptrig[2];                                /* the physical triggers past their press point (hysteresis): PAD_TRIGGER_* pressed */
/* "shoulder_buttons" (shared): "triggers", the default: the triggers are the game's L and R and the bumpers the other pair
 * (the touch cursor; a PS TV's L2/R2); "bumpers": the other way round, as a PS TV's own pad has it. Read with the bindings
 * (kb_reload: at start and as the menu closes, when nothing is held) */
static int shoulders_swapped;
static volatile int pad_gyro;               /* the pad has a gyroscope and accelerometer streaming (motion.c) */
void motion_feed_accel(const float s[3], uint64_t t_ns); void motion_feed_gyro(const float s[3], uint64_t t_ns);
void motion_recenter(void); void motion_pause(void); void motion_lost(void); void motion_feed_virtual(float angle, uint64_t t_ns); int motion_use_virtual(int on, float *roll);
int window_gyro_present(void) { return pad_gyro; }
static SDL_Window *win;

/* ---- keyboard + mouse (settings "input_mode": auto | pad | kbm, default auto; "mouse_look" 1, "mouse_sens"
 * 1.0, "mouse_invert" 0, "bind_<action>" an SDL key name). auto: the scheme follows the device last used --
 * a bound key switches to keyboard+mouse, a pad button or stick back to the pad. With keyboard+mouse on
 * (and the menu closed, the window focused, Alt not held) the mouse is captured: its motion is the look,
 * the left button R (fire), the right L (aim); holding Alt frees the cursor, which is then the touch panel
 * as before (left button front, right rear). The keys are a PC layout by default (WASD the left stick,
 * Space Cross, ...), every one rebindable on the menu's Controls page.
 * The look: a game with a raw-look hook (hooks.c, e.g. uc_mouse_look) takes the motion each game frame
 * through window_mouse_delta and turns it into its camera directly, no stick curve in between; with no
 * such hook taking it (none for the game, or not in play) the motion is a right-stick stand-in instead.
 * The window thread writes, game threads read: the motion is two fixed-point accumulators, exchanged. */
static int kbm_auto;                       /* auto mode's current choice: 1 keyboard+mouse, 0 pad */
static char kbm_why[48];                   /* what made that choice last (logged as the scheme changes) */
static volatile int kbm_on, rel_on;
static uint64_t rel_since_us;              /* when the capture last began (rel_on) */        /* keyboard+mouse in use; the mouse captured (looking) */
static int mouse_dx_q8, mouse_dy_q8;       /* motion since a raw-look hook last took it, x256 (atomics) */
static int look_dx_q8, look_dy_q8;         /* the same motion, for the right-stick stand-in (this thread) */
static volatile uint64_t raw_taken_us;     /* when a raw-look hook last took the motion */
static int kbm_lmb, kbm_rmb;               /* captured mouse buttons held (R, L) */
/* Tilt (motion.c's virtual pad): Uncharted's balance beams and river slide are steered by tilting the Vita, and
 * keyboard and mouse have no gyro. In a tilt section (window_tilt_tick: the section's per-frame update, hooked in
 * hooks.c) movement is restricted, so the move-left/right keys (A / D) tilt -- easing to a full tilt while held,
 * back to level on release -- and a pad without a gyro tilts with its left stick; that stick's left/right is held
 * back from the game there (window_input). The mouse stays the look. A gyro pad in hand tilts itself. */
static volatile uint64_t tilt_tick_ns;     /* the game's last tilt-section tick (window_tilt_tick, any thread; SDL_GetTicksNS) */
static int tilt_section;                   /* in a tilt section: a tick within the last 0.25 s (this thread, each frame) */
static volatile int tilt_kind;             /* what the section is (window_tilt_tick): 1 a balance beam, 2 a slide -- the toast's wording */
static float tilt;                         /* radians, positive = the right side down */
#define TILT_MAX 0.70f                     /* ~40 degrees either way */
/* the game is in a tilt section this frame (a hook on the section's per-frame update, hooks.c): the section lasts
 * while these keep coming and lapses 0.25 s after the last (a paused game stops them too) */
void window_tilt_tick(int kind) { tilt_kind = kind; __atomic_store_n(&tilt_tick_ns, SDL_GetTicksNS(), __ATOMIC_RELAXED); }
/* the keyboard's bindings (kb_bind.h: the table, its groups and Vita3K's default keys; KB-MAP) and here, each one's
 * Vita button bit (0: a stick direction, or the PS button -- the menu) */
typedef struct { uint32_t bit; SDL_Keycode kc; int held; } KbBind;
static KbBind kb_binds[KB_N] = {
	[KB_UP] = {UP}, [KB_DOWN] = {DOWN}, [KB_LEFT] = {LEFT}, [KB_RIGHT] = {RIGHT},
	[KB_CROSS] = {CROSS}, [KB_CIRCLE] = {CIRCLE}, [KB_SQUARE] = {SQUARE}, [KB_TRIANGLE] = {TRIANGLE},
	[KB_L] = {LTRIG}, [KB_R] = {RTRIG}, [KB_START] = {START}, [KB_SELECT] = {SELECT},
	[KB_L2] = {PAD_L2}, [KB_R2] = {PAD_R2}, [KB_L3] = {L3}, [KB_R3] = {R3},
};
static void tilt_section_update(void) {
	uint64_t t = __atomic_load_n(&tilt_tick_ns, __ATOMIC_RELAXED);
	int on = t && SDL_GetTicksNS() - t < 250000000ull;
	if (on && !tilt_section) {   /* what tilts, as a badge (overlay.cpp) */
		const char *title = tilt_kind == 2 ? "Slide" : "Balance", *verb = tilt_kind == 2 ? "steer" : "tilt";
		char msg[160];
		if (kbm_on) snprintf(msg, sizeof msg, "[%s] [%s] %s left / right", SDL_GetKeyName(kb_binds[KB_MOVE_LEFT].kc), SDL_GetKeyName(kb_binds[KB_MOVE_RIGHT].kc), verb);
		else if (!pad_gyro) snprintf(msg, sizeof msg, "Left stick: %s left / right", verb);
		else snprintf(msg, sizeof msg, "Tilt the controller to %s", verb);
		overlay_toast_titled(title, msg, 5.0);
	}
	tilt_section = on;
}
/* (UI-01n) on-screen buttons for playing by touch alone (touch_controls.h): "osb" auto|on|off, "osb_size", and
 * (Senran v12) "osb_alpha" 0.05..1, "osb_layout_preset" standard|compact|wide, "osb_vibrate" 0|1. A touchscreen
 * finger that lands on one while they show presses it (the D-pad by direction, a stick by how far from its centre) until
 * it lifts -- sliding across the face buttons presses the one under it; every other finger stays the front touch panel.
 * auto: they show once a finger touches the screen, and hide at the next controller or key press. The settings are
 * cached here (osb_reload: at start and as the menu closes, with the keys); overlay.cpp's Controls page previews
 * size/alpha/layout live from the settings while it is open, and the cache takes over again when it closes. */
static int osb_mode = OSB_AUTO; static float osb_size = 1.0f, osb_alpha = 1.0f;
static int osb_layout_preset = OSB_LAYOUT_STANDARD, osb_vibrate_on, osb_touch_mode, osb_edit_on, vita_touch_on, osb_mobile_dpad_on = 1;   /* v39/v41: "osb_touch_mode" emulator|macro|mobile */
static volatile int osb_touch_last;   /* (auto) the last input was a finger on the screen */
static int osb_fdown[ST_FINGERS], osb_fctl[ST_FINGERS]; static SDL_FingerID osb_fid[ST_FINGERS]; static float osb_fx[ST_FINGERS], osb_fy[ST_FINGERS];
static volatile unsigned osb_buttons, osb_held;
static volatile unsigned press_latch; static volatile uint64_t press_latch_us;   /* Senran v39: down-transitions latched until the guest's next ctrl read, so a tap shorter than the 33 ms sampling window is delivered instead of vanishing (level-only state dropped it); expires in window_input */
static void press_latch_add(unsigned bits) { if (bits) { __atomic_fetch_or(&press_latch, bits, __ATOMIC_RELAXED); __atomic_store_n(&press_latch_us, now_us(), __ATOMIC_RELAXED); } }   /* the Vita buttons they press; which controls a finger holds (1 << OSB_*) */
static volatile int osb_stick_on[2]; static volatile uint8_t osb_sv[4]; static volatile float osb_knob[4];
static OsbLayout osb_L;
static int edit_active, edit_ctl; static SDL_FingerID edit_id;
static int macro_step_delay_ms = OSB_MACRO_DELAY_DEFAULT_MS;   /* v123: "macro_step_delay_ms" 0..1000, default 300 */
static OsbMacroSeq macro_seq_frantic, macro_seq_aerial;   /* v123: R first, Triangle/Circle after the delay (touch_controls.h) */
static int camera_area = OSB_CAM_AREA_FULL;   /* v108: "camera_area" full (default) | right (legacy boxed) */
static int cam_active, cam_pending; static float cam_px, cam_py; static SDL_FingerID cam_id; static float cam_lx, cam_ly;   /* v39 Macro / v41 Mobile camera swipe */
static int joy_pending, joy_active; static SDL_FingerID joy_id; static float joy_bx, joy_by, joy_hx, joy_hy, joy_ring_r, joy_unit; static int analog_follow, joy_follow; /* v109; v110 joy_follow = snapshot at landing */   /* v41 Mobile floating joystick: base = where the left thumb landed */
static volatile uint8_t cam_sv[2] = {128, 128}; static volatile uint64_t cam_us;
static void osb_reload(void) {
	char b[16]; osb_mode = getenv("RECOMP_OSB") ? osb_mode_parse(getenv("RECOMP_OSB")) : osb_mode_parse(settings_str("osb", "auto", b, sizeof b));
	osb_size = (float)settings_float("osb_size", 1.0);
	{ char av[32]; osb_alpha = osb_alpha_parse(settings_str("osb_alpha", "0.5", av, sizeof av)); }   /* v89: empty/junk = default */
	osb_layout_preset = osb_layout_preset_parse(settings_str("osb_layout_preset", "standard", b, sizeof b));
	osb_vibrate_on = settings_int("osb_vibrate", 0) != 0;
	{ char m[16]; osb_touch_mode = osb_touch_mode_parse(settings_str("osb_touch_mode", "mobile", m, sizeof m)); }
	osb_edit_on = settings_int("osb_edit", 0) != 0;
	vita_touch_on = settings_int("vita_touch", 1) != 0;
	osb_mobile_dpad_on = settings_int("osb_mobile_dpad", 1) != 0;   /* v41: small Mobile D-pad above the joystick, hideable */
	{ char m[16]; camera_area = osb_camera_area_parse(settings_str("camera_area", "full", m, sizeof m)); }   /* v108 */
	{ char m[16]; analog_follow = osb_analog_follow_parse(settings_str("analog_follow", "fixed", m, sizeof m)); }   /* v109: base follow limit, deadzone separate */
	{ char m[32]; macro_step_delay_ms = osb_macro_delay_parse(settings_str("macro_step_delay_ms", "300", m, sizeof m)); }   /* v123: Frantic/Aerial step delay, empty/junk = 300 */
	osb_macro_seq_cancel(&macro_seq_frantic); osb_macro_seq_cancel(&macro_seq_aerial);   /* v123: a reload (start/menu close) never leaves a sequence running into the game */
	{ static int said = -1; int sig = osb_touch_mode * 32 + camera_area * 16 + analog_follow * 4 + vita_touch_on * 2 + osb_edit_on;   /* v40: the log must prove the control mode (v39's could not) */
	  static int said_delay = -1;
	  if (sig != said || macro_step_delay_ms != said_delay) { said = sig; said_delay = macro_step_delay_ms; fprintf(stderr, "    controls: mode %s camera_area %s analog_follow %s vita_touch %d edit %d macro_step_delay_ms %d (Frantic R->Triangle, Aerial R->Circle)\n", osb_touch_mode_name(osb_touch_mode), osb_camera_area_name(camera_area), osb_analog_follow_name(analog_follow), vita_touch_on, osb_edit_on, macro_step_delay_ms); } }
}
static int osb_effective_preset(void) { return osb_touch_mode == OSB_TOUCH_MACRO ? OSB_LAYOUT_MACRO : osb_touch_mode == OSB_TOUCH_MOBILE ? OSB_LAYOUT_MOBILE : osb_layout_preset; }
/* v39/v41 custom positions, ALL modes: osb_pos_<emulator|macro|mobile>_<name>_x/y = centre as a window fraction,
 * -1/unset = layout default. Applied identically to hit-testing (here) and drawing (overlay.cpp via
 * window_osb_apply_custom), so a finger presses what is drawn. */
void window_osb_apply_custom(OsbLayout *L, float w, float h, int mode) {
	/* v54: parsed custom values cached per mode against settings_gen(). This runs
	 * on every present (draw) and hit-test; uncached it was ~75 settings lookups
	 * (mutex + linear scan + snprintf/sscanf/atof) per present in Mobile mode.
	 * Any settings write (drag edit, sliders, reset) bumps the gen and the next
	 * apply re-reads, so editing stays live. */
	struct OsbCustom { unsigned gen; int valid; unsigned macro_bits[OSB_CUSTOM_N];
		char label[OSB_N][32]; float scale[OSB_N]; float alpha[OSB_N]; double fx[OSB_N], fy[OSB_N]; int on[OSB_N]; };   /* vc200 on: -1 unset, 0 off, 1 explicit on */   /* v86: per-button opacity back (v49 keys, cached here like pos/scale/label, so drawing pays no per-frame settings lookup) */
	static struct OsbCustom cache[3];
	if (mode < 0 || mode > 2) mode = 0;
	struct OsbCustom *C = &cache[mode];
	const unsigned gen = settings_gen();
	if (!C->valid || C->gen != gen) {
		C->valid = 1; C->gen = gen;
		for (int n = 0; n < OSB_CUSTOM_N; n++) {
			char k[64], v[32]; snprintf(k, sizeof k, "osb_macro_%s_custom%d", osb_touch_mode_name(mode), n);
			C->macro_bits[n] = (unsigned)strtoul(settings_str(k, "", v, sizeof v), NULL, 16) & 0xF3F9u;
		}
		for (int i = 0; i < OSB_N; i++) {
			if (i == OSB_CAMERA) { C->label[i][0] = 0; C->scale[i] = 1.0f; C->alpha[i] = 1.0f; C->fx[i] = C->fy[i] = -1; C->on[i] = -1; continue; }   /* v57 bisect */
			char lk[64], lv[32]; snprintf(lk, sizeof lk, "osb_label_%s_%s", osb_touch_mode_name(mode), osb_ctrl_name(i));
			const char *t = settings_str(lk, "", lv, sizeof lv);
			int j = 0; for (; t[j] && j < 24; j++) C->label[i][j] = (t[j] < 32 || t[j] == 127) ? ' ' : t[j];
			C->label[i][j] = 0;
			char sk[64]; snprintf(sk, sizeof sk, "osb_scale_%s_%s", osb_touch_mode_name(mode), osb_ctrl_name(i));
			float sc = (float)settings_float(sk, 1.0); if (!(sc >= 0.5f)) sc = sc > 0 ? 0.5f : 1.0f; if (sc > 2.0f) sc = 2.0f;
			C->scale[i] = sc;
			char ak[64]; osb_alpha_key(ak, sizeof ak, mode, i);   /* v86: osb_alpha_<mode>_<name>, Aerial included via osb_ctrl_name */
			{ char av[32]; C->alpha[i] = osb_alpha_parse(settings_str(ak, "1", av, sizeof av)); }
			char ok[64], ov[16]; osb_on_key(ok, sizeof ok, mode, i);   /* vc200 osb_on_<mode>_<name> */
			C->on[i] = osb_on_parse(settings_str(ok, "", ov, sizeof ov));
			char k[64], v[64]; double fx = -1, fy = -1;
			snprintf(k, sizeof k, "osb_pos_%s_%s", osb_touch_mode_name(mode), osb_ctrl_name(i));
			if (sscanf(settings_str(k, "", v, sizeof v), "%lf,%lf", &fx, &fy) != 2) fx = fy = -1;
			C->fx[i] = fx; C->fy[i] = fy;
		}
	}
	{ static unsigned said_gen[3]; if (said_gen[mode] != gen + 1) { said_gen[mode] = gen + 1;   /* vc200 log proof, once per settings change */
		char off[256]; int n = 0; off[0] = 0;
		for (int i = 0; i < OSB_N; i++) if (C->on[i] == 0 && osb_on_toggleable(i)) n += snprintf(off + n, sizeof off - n, "%s%s", n ? "," : "", osb_ctrl_name(i));
		fprintf(stderr, "    controls: osb_on %s off=[%s]\n", osb_touch_mode_name(mode), off); } }
	/* v44 custom macro slots: activated here (the one place draw + hit both pass
	 * through) with a default box top-centre; pos/scale/label below then apply. */
	for (int n = 0; n < OSB_CUSTOM_N; n++) {
		unsigned bits = C->macro_bits[n];
		OsbCtrl *c = &L->c[OSB_CUSTOM0 + n];
		if (!bits) { c->w = c->h = 0; c->bit = 0; continue; }
		const float sz = L->unit * 1.05f;
		c->w = c->h = sz; c->round = 1; c->bit = bits;
		c->x = w * (0.38f + 0.08f * (n % 4)) - sz * 0.5f;
		c->y = h * (n < 4 ? 0.16f : 0.30f) - sz * 0.5f;
	}
	/* v197: the Mobile default hides Limit (fresh/reset); a saved custom
	 * Limit (its own pos/scale keys) is restored first so the loop below
	 * applies its saved label/scale/centre/opacity exactly as before.
	 * No saved Limit placement = no button; nothing written or deleted. */
	if (mode == OSB_TOUCH_MOBILE && C->on[OSB_LIMIT] != 0)
		osb_mobile_limit_restore_ex(L, C->fx[OSB_LIMIT], C->fy[OSB_LIMIT],
					 C->scale[OSB_LIMIT], C->on[OSB_LIMIT] == 1);   /* vc200: explicit ON restores Limit; OFF hides even a saved custom one */
	for (int i = 0; i < OSB_N; i++) {
		L->c[i].alpha = C->alpha[i];   /* v86: drawing only; hit-testing never reads it */
		L->c[i].disabled = C->on[i] == 0 && osb_on_toggleable(i);   /* vc200 off: box kept for editor/settings, draw+hit skip it (menu/camera never) */
		if (L->c[i].w <= 0) continue;
		if (C->label[i][0]) L->c[i].label = C->label[i];
		/* v43 per-button size around the centre; Menu stays fixed. */
		if (i != OSB_MENU && C->scale[i] != 1.0f) {
			float sc = C->scale[i];
			float cx = L->c[i].x + L->c[i].w * 0.5f, cy = L->c[i].y + L->c[i].h * 0.5f;
			L->c[i].w *= sc; L->c[i].h *= sc; L->c[i].x = cx - L->c[i].w * 0.5f; L->c[i].y = cy - L->c[i].h * 0.5f;
			if (L->c[i].x < 0) L->c[i].x = 0; if (L->c[i].y < 0) L->c[i].y = 0;
			if (L->c[i].x > w - L->c[i].w) L->c[i].x = w - L->c[i].w > 0 ? w - L->c[i].w : 0;
			if (L->c[i].y > h - L->c[i].h) L->c[i].y = h - L->c[i].h > 0 ? h - L->c[i].h : 0;
		}
		double fx = C->fx[i], fy = C->fy[i];
		if (fx >= 0 && fx <= 1) { L->c[i].x = (float)fx * w - L->c[i].w * 0.5f; if (L->c[i].x < 0) L->c[i].x = 0; if (L->c[i].x > w - L->c[i].w) L->c[i].x = w - L->c[i].w; }
		if (fy >= 0 && fy <= 1) { L->c[i].y = (float)fy * h - L->c[i].h * 0.5f; if (L->c[i].y < 0) L->c[i].y = 0; if (L->c[i].y > h - L->c[i].h) L->c[i].y = h - L->c[i].h; }
	}
}
static void osb_layout_now(OsbLayout *L, float w, float h, int menu) {
	osb_layout_ex(L, w, h, osb_size, menu, osb_effective_preset());
	window_osb_apply_custom(L, w, h, osb_touch_mode);
	if (osb_touch_mode == OSB_TOUCH_MOBILE && !osb_mobile_dpad_on && !osb_edit_on) L->c[OSB_DPAD].w = L->c[OSB_DPAD].h = 0;   /* hidden (edit mode still shows it to drag) */
}
/* (v12) "osb_vibrate": one short tick through SDL's haptic rumble, opened lazily on the first press that wants
 * it (never at start, never while the setting is off). On Android SDL lists the phone's own vibrator service as
 * a haptic device ("VIBRATOR_SERVICE", SDLControllerManager.pollHapticDevices) beside any controller's, so the
 * phone ticks with no JNI of ours; that device is preferred, else the first haptic there is. Best effort: no
 * device, no rumble support or a device that went away is silence, retried at most every 5 s, never a crash. */
static SDL_Haptic *osb_haptic; static uint64_t osb_haptic_try_ms, osb_vibrate_last_ms; static unsigned osb_prev_held;
static void osb_vibrate_pulse(void) {
	const uint64_t now = SDL_GetTicks();
	if (!osb_haptic) {
		if (osb_haptic_try_ms && now - osb_haptic_try_ms < 5000) return;
		osb_haptic_try_ms = now;
		if (!SDL_WasInit(SDL_INIT_HAPTIC) && !SDL_InitSubSystem(SDL_INIT_HAPTIC)) return;
		int n = 0; SDL_HapticID *ids = SDL_GetHaptics(&n);
		SDL_HapticID pick = 0;
		for (int i = 0; ids && i < n; i++) {
			const char *nm = SDL_GetHapticNameForID(ids[i]);
			if (!pick) pick = ids[i];
			if (nm && strstr(nm, "VIBRATOR")) { pick = ids[i]; break; }
		}
		SDL_free(ids);
		if (!pick || !(osb_haptic = SDL_OpenHaptic(pick))) return;
		if (!SDL_InitHapticRumble(osb_haptic)) { SDL_CloseHaptic(osb_haptic); osb_haptic = NULL; return; }
	}
	if (!SDL_PlayHapticRumble(osb_haptic, 0.45f, 20)) {   /* gone (unplugged): drop it, the next press retries */
		SDL_CloseHaptic(osb_haptic); osb_haptic = NULL; osb_haptic_try_ms = now;
	}
}
static void osb_macro_tick(void);   /* v123: defined after osb_dlg_feed; the loop calls it so step 2 fires with no finger event */
static void osb_update(void) {   /* the fingers on them -> the buttons, the sticks, what's drawn pressed */
	unsigned bits = 0, held = 0; int on[2] = {0, 0};
	int frantic_held = 0, aerial_held = 0;   /* v123: two-step macros, bits from the sequences below, not osb_bits */
	if (joy_active && osb_L.c[OSB_LSTICK].disabled) { joy_active = joy_pending = 0; }   /* vc200 analog off mid-drag */
	if (joy_active) { OsbCtrl *jc = &osb_L.c[OSB_LSTICK]; jc->x = joy_bx - jc->w * 0.5f; jc->y = joy_by - jc->h * 0.5f; }   /* v41: the floating base, wherever the layout was recomputed since */
	for (int i = 0; i < ST_FINGERS; i++) {
		if (!osb_fdown[i]) continue;
		const int c = osb_fctl[i]; if (c >= 0 && c < OSB_N && osb_L.c[c].disabled) continue;   /* vc200 turned off mid-hold */
		held |= 1u << c;
		if (c == OSB_FRANTIC) { frantic_held = 1; continue; }
		if (c == OSB_AERIAL) { aerial_held = 1; continue; }
		if (c == OSB_LSTICK || c == OSB_RSTICK) {
			/* (v12) the touch stick through the same sensitivity / dead zone as a controller's (stick_reload's
			 * cache; sens 1, dead 0 -- the defaults -- is the old osb_stick byte for byte) */
			const int k = c == OSB_RSTICK; uint8_t sx, sy;
			osb_stick_ex(&osb_L.c[c], osb_fx[i], osb_fy[i], stick_sens[k], stick_dead[k], &sx, &sy);
			osb_sv[2 * k] = sx; osb_sv[2 * k + 1] = sy; osb_knob[2 * k] = osb_fx[i]; osb_knob[2 * k + 1] = osb_fy[i]; on[k] = 1;
		} else bits |= osb_bits(&osb_L, c, osb_fx[i], osb_fy[i]);
	}
	/* v123: Frantic = R, then Triangle after macro_step_delay_ms (default
	 * 300); Aerial = R, then Circle after the same delay. A tap completes
	 * even after the finger lifts (step 2 held 150 ms); held keeps both
	 * until lift; delay 0 is the old simultaneous press. The log lines are
	 * the proof: step1 at the press, step2 with the measured elapsed. */
	{ const unsigned long long now_ms = now_us() / 1000; int edge = 0;
	  bits |= osb_macro_seq_bits(&macro_seq_frantic, frantic_held, now_ms, macro_step_delay_ms, OSB_BIT_R, OSB_BIT_TRIANGLE, &edge);
	  if (edge == 1) fprintf(stderr, "    macro: frantic step1 R delay %dms%s\n", macro_seq_frantic.delay_ms, macro_seq_frantic.delay_ms == 0 ? " (step2 Triangle immediate)" : "");
	  else if (edge == 2) fprintf(stderr, "    macro: frantic step2 R+Triangle after %llums (delay %dms held %d)\n", now_ms - macro_seq_frantic.start_ms, macro_seq_frantic.delay_ms, frantic_held);
	  edge = 0;
	  bits |= osb_macro_seq_bits(&macro_seq_aerial, aerial_held, now_ms, macro_step_delay_ms, OSB_BIT_R, OSB_BIT_CIRCLE, &edge);
	  if (edge == 1) fprintf(stderr, "    macro: aerial step1 R delay %dms%s\n", macro_seq_aerial.delay_ms, macro_seq_aerial.delay_ms == 0 ? " (step2 Circle immediate)" : "");
	  else if (edge == 2) fprintf(stderr, "    macro: aerial step2 R+Circle after %llums (delay %dms held %d)\n", now_ms - macro_seq_aerial.start_ms, macro_seq_aerial.delay_ms, aerial_held); }
	if (!overlay_dialog_active()) press_latch_add(bits & ~osb_buttons);   /* v40: a save-dialog confirm tap belongs to the dialog, not the game's next ctrl read */
	osb_buttons = bits; osb_held = held; osb_stick_on[0] = on[0]; osb_stick_on[1] = on[1];
	if (osb_vibrate_on && osb_vibrate_due(osb_prev_held, held, osb_vibrate_last_ms, SDL_GetTicks())) {
		osb_vibrate_last_ms = SDL_GetTicks(); osb_vibrate_pulse();
	}
	osb_prev_held = held;
}
static void osb_release(void) { for (int i = 0; i < ST_FINGERS; i++) osb_fdown[i] = 0; joy_pending = joy_active = 0; cam_pending = cam_active = 0; cam_sv[0] = cam_sv[1] = 128; osb_macro_seq_cancel(&macro_seq_frantic); osb_macro_seq_cancel(&macro_seq_aerial); osb_update(); }   /* v123: forced release (menu/dialog/controller) cancels a pending macro step; a normal finger lift does not come through here, so a tap still completes */
int window_osb_joy(float *bx, float *by) { *bx = joy_bx; *by = joy_by; return joy_pending || joy_active; }   /* v41: overlay draws the floating base here */
int window_gamepad_connected(void);
int window_osb_mode(void) { return osb_mode; }   /* (UI-02e: the start hint names the off switch while they can show) */
int window_osb_shown(void) { return osb_visible(osb_mode, osb_touch_last, window_gamepad_connected()); }   /* (UI-02e: auto never with a controller connected) */
/* for overlay.cpp's drawing: shown now; the size / opacity / layout-preset settings (the cache above), which
 * controls a finger holds, the D-pad's directions, the stick fingers (window points) */
int window_osb_state(float *size, float *alpha, int *preset, unsigned *held, unsigned *bits, float knob[4]) {
	*size = osb_size; *alpha = osb_alpha; *preset = osb_effective_preset();
	*held = osb_held; *bits = osb_buttons; for (int i = 0; i < 4; i++) knob[i] = osb_knob[i];
	return window_osb_shown();
}
/* a controller or the keyboard took over: auto hides them, and what a finger held on them lets go */
static void osb_other_input(void) { if (osb_touch_last) { osb_touch_last = 0; if (osb_mode == OSB_AUTO) osb_release(); } }
/* (UI-02b) the player's controller: settings "pad_device" names one (SDL's name for it; "" = automatic, the first one).
 * pad_choose opens that one when it is connected, else the first one there -- as a pad connects or goes, and when the
 * setting may have changed (the menu closed): a chosen pad that is gone falls back to another instead of to none, and
 * takes over again when it comes back */
static char pad_want[128];
static int pad_rechoose;
static void kb_reload(void) {   /* the bindings from settings (at start, and when the menu closes: a rebind may have changed them) */
	for (int i = 0; i < KB_N; i++) {
		char b[48]; const char *name = settings_str(kb_defs[i].key, kb_defs[i].def, b, sizeof b);
		SDL_Keycode k = SDL_GetKeyFromName(name);
		/* "none": unbound (its key went to another action: window_kb_bind, the launcher's bind_write) -- it stays so, instead
		 * of coming back as the default and sharing that key with the action now holding it; "" or a name SDL doesn't
		 * know: the default */
		kb_binds[i].kc = !strcmp(name, "none") ? SDLK_UNKNOWN : k != SDLK_UNKNOWN ? k : SDL_GetKeyFromName(kb_defs[i].def);
	}
	char sb[16]; shoulders_swapped = !strcmp(settings_str("shoulder_buttons", "triggers", sb, sizeof sb), "bumpers");
	osb_reload();
	stick_reload();   /* (UI-04b) */
	{	char b[128]; snprintf(pad_want, sizeof pad_want, "%s", settings_str("pad_device", "", b, sizeof b)); pad_rechoose = 1; }   /* (UI-02b) */
}
int window_kb_count(void) { return KB_N; }
const char *window_kb_label(int i) { return i >= 0 && i < KB_N ? kb_defs[i].label : ""; }
const char *window_kb_group(int i) { return i >= 0 && i < KB_N ? kb_defs[i].group : ""; }   /* (KB-MAP: the menu's headings) */
const char *window_kb_key_name(int i) { return i >= 0 && i < KB_N ? SDL_GetKeyName(kb_binds[i].kc) : ""; }
SDL_Keycode window_kb_key(int i) { return i >= 0 && i < KB_N ? kb_binds[i].kc : SDLK_UNKNOWN; }
void window_kb_bind(int i, SDL_Keycode k) {   /* the menu's Rebind: that action now on that key (a key another action had is taken from it) */
	if (i < 0 || i >= KB_N || k == SDLK_UNKNOWN) return;
	for (int j = 0; j < KB_N; j++) if (j != i && kb_binds[j].kc == k) { kb_binds[j].kc = SDLK_UNKNOWN; settings_set_str(kb_defs[j].key, "none"); }
	kb_binds[i].kc = k; settings_set_str(kb_defs[i].key, SDL_GetKeyName(k)); settings_save();
}
void window_kb_reset(void) { for (int i = 0; i < KB_N; i++) settings_set_str(kb_defs[i].key, kb_defs[i].def); settings_save(); kb_reload(); }
int window_kbm_active(void) { return kbm_on; }
/* U11: the pad -> Vita bindings (settings key, label, the Vita bit); the pad button itself lives in pad_map, from
 * the pad_bind_* settings ("" = the built-in default, "none" = unbound). pad_bind.c owns the mapping; this is the
 * settings table and the menu's flow (window_pad_*: a Change/Reset like the keys, "a button another action had is
 * taken from it"). PAD-MAP: every Vita and PS TV button is a row -- L and R, a PS TV's L2 and R2 (on a handheld the touch
 * cursor's pair: pad_second), the PS button (the menu) -- on any button, a bumper, a trigger or Guide; the Back+Start
 * combo stays the menu's whatever the rows say. A button the Vita has no use for (a paddle, Misc) is refused. */
typedef struct { const char *key, *label; uint32_t bit; } PadBind;
static const PadBind pad_binds[] = {
	{"pad_bind_cross", "Cross", CROSS}, {"pad_bind_circle", "Circle", CIRCLE},
	{"pad_bind_square", "Square", SQUARE}, {"pad_bind_triangle", "Triangle", TRIANGLE},
	{"pad_bind_start", "Start", START}, {"pad_bind_select", "Select", SELECT},
	{"pad_bind_up", "D-pad up", UP}, {"pad_bind_down", "D-pad down", DOWN},
	{"pad_bind_left", "D-pad left", LEFT}, {"pad_bind_right", "D-pad right", RIGHT},
	{"pad_bind_l3", "L3", L3}, {"pad_bind_r3", "R3", R3},
	{"pad_bind_l", "L (PS TV: L1)", LTRIG}, {"pad_bind_r", "R (PS TV: R1)", RTRIG},
	{"pad_bind_l2", "L2 (PS TV) / front touch cursor", PAD_L2}, {"pad_bind_r2", "R2 (PS TV) / rear touch cursor", PAD_R2},
	{"pad_bind_ps", "PS button (the menu)", 0},
};
enum { PAD_N = (int)(sizeof pad_binds / sizeof pad_binds[0]) };
static int pad_map[PADB_N];
static void pad_reload(void) {   /* the bindings from settings (at start, and as the menu closes) */
	char sb[16]; shoulders_swapped = !strcmp(settings_str("shoulder_buttons", "triggers", sb, sizeof sb), "bumpers");   /* (the shoulders' default pairs) */
	for (int i = 0; i < PADB_N; i++) {
		char b[24]; const char *name = settings_str(pad_binds[i].key, "", b, sizeof b);
		const int def = pad_bind_default_swapped(i, shoulders_swapped);
		if (!name[0]) pad_map[i] = def;
		else if (!strcmp(name, "none")) pad_map[i] = -1;
		else { int btn = pad_bind_name_button(name); pad_map[i] = btn >= 0 ? btn : def; }
	}
}
int window_pad_count(void) { return PAD_N; }
const char *window_pad_label(int i) { return i >= 0 && i < PAD_N ? pad_rows[i].label : ""; }   /* (MAP-UI: catalog ids, pad_rows.h) */
const char *window_pad_group(int i) { return i >= 0 && i < PAD_N ? pad_rows[i].group : ""; }
int window_pad_order(int k) { return k >= 0 && k < PAD_N ? pad_row_order[k] : -1; }   /* the k-th row shown */
const char *window_pad_button_name(int i) {
	if (i < 0 || i >= PAD_N) return "";
	if (pad_map[i] < 0) return "none";
	const char *n = pad_bind_button_name(pad_map[i]);
	return n ? n : "none";
}
int window_pad_bind(int i, int button) {   /* the menu's Change: that action now on this button (a button another
                                            * action had is taken from it). 1 = bound; 0 = refused (a button the
                                            * mapping doesn't use: a paddle, Misc). button: an SDL_GamepadButton or PAD_TRIGGER_* */
	if (i < 0 || i >= PAD_N || !pad_bind_button_name(button)) return 0;
	for (int j = 0; j < PAD_N; j++) if (j != i && pad_map[j] == button) { pad_map[j] = -1; settings_set_str(pad_binds[j].key, "none"); }
	pad_map[i] = button;
	settings_set_str(pad_binds[i].key, pad_bind_button_name(button));
	settings_save();
	return 1;
}
void window_pad_reset(void) { for (int i = 0; i < PAD_N; i++) settings_set_str(pad_binds[i].key, ""); settings_save(); pad_reload(); }
/* a game's raw-look hook, once per game frame: the mouse's motion since its last call, in counts (y down),
 * and whether the mouse is looking at all (0: nothing to apply, the deltas are 0) */
/* RECOMP_INPUT_MOUSE="from-to:dx,dy;...": mouse counts per call over presented-frame ranges -- a headless
 * test's mouse (the raw-look hooks), as RECOMP_INPUT_STICKS is its sticks (display.c) */
extern uint64_t display_frames(void);
static int mouse_script(float *ix, float *iy) {
	static const char *s = (const char *)-1; if (s == (const char *)-1) s = getenv("RECOMP_INPUT_MOUSE");
	int hit = 0; uint64_t f = display_frames();
	for (const char *q = s; q && *q; ) {
		unsigned long a = strtoul(q, (char **)&q, 10), z = a; float vx = 0, vy = 0;
		if (*q == '-') z = strtoul(q + 1, (char **)&q, 10);
		if (*q == ':') { vx = strtof(q + 1, (char **)&q); if (*q == ',') vy = strtof(q + 1, (char **)&q); }
		if (f >= a && f <= z) { *ix += vx; *iy += vy; hit = 1; }
		if (*q == ';') q++; else break;
	}
	return hit;
}
int window_mouse_delta(float *dx, float *dy) {
	int x = __atomic_exchange_n(&mouse_dx_q8, 0, __ATOMIC_RELAXED), y = __atomic_exchange_n(&mouse_dy_q8, 0, __ATOMIC_RELAXED);
	raw_taken_us = now_us();
	float ix = 0, iy = 0; int scripted = mouse_script(&ix, &iy);
	if (!rel_on && !scripted) { *dx = *dy = 0; return 0; }
	*dx = (rel_on ? x / 256.0f : 0) + ix; *dy = (rel_on ? y / 256.0f : 0) + iy; return 1;
}
float window_mouse_sens(void) { return (float)settings_float("mouse_sens", 1.0); }
int window_mouse_invert(void) { return settings_int("mouse_invert", 0) != 0; }
/* direct mouse aim (raw look: a game's hook writing mouse counts into its camera, hooks.c), the menu's Mouse aim and F8
 * live (setting raw_look): on by default in a played run -- a game with no such hook, or a hook not in play, leaves the
 * motion to the stick stand-in above by itself, so it never takes the mouse look away. Off: always the stand-in, which
 * the stick's own curve and speed make stepped and late (a fresh install's Killzone, 2026-10-22). A scripted run
 * (RECOMP_HEADLESS) keeps the stand-in, as its recorded input was made with */
static int raw_look = -1;
int window_raw_look(void) {
	if (raw_look < 0) raw_look = getenv("RECOMP_RAW_LOOK") ? atoi(getenv("RECOMP_RAW_LOOK")) != 0 : settings_int("raw_look", getenv("RECOMP_HEADLESS") ? 0 : 1) != 0;   /* (RECOMP_RAW_LOOK: a test's) */
	return raw_look;
}
void window_set_raw_look(int on) { raw_look = on != 0; settings_set_int("raw_look", raw_look); settings_save(); }
static void raw_look_toggle(void) {
	window_set_raw_look(!window_raw_look());
	overlay_toast_titled("Mouse aim", raw_look ? "Direct: the game turns as far as the mouse moves [F8]" : "Stick: the mouse drives the right stick [F8]", 3.0);
}
static int kb_find(SDL_Keycode k) { for (int i = 0; i < KB_N; i++) if (kb_binds[i].kc == k && k != SDLK_UNKNOWN) return i; return -1; }

/* ---- picture fit: forced Pas (fit) only. The old Penyesuaian gambar
 * (fit/stretch/fill) and Widescreen rows are one Hor+ setting now
 * (aspect_ratio below: Mati/16:10/3:2/21:9/32:9/Jendela, default
 * native/Asli). Stretch (squash) and fill (crop) are gone: present_rect
 * always letterboxes the whole picture, Hor+ widens the view instead,
 * and a movie/cutscene always presents FIT at its native ratio.
 * A saved aspect=stretch/fill migrates to aspect=fit at startup
 * (window_open, logged). One function computes both rects (the present
 * loop's blit AND mouse_to_touch's inverse) so a touch always lands
 * under the pixel it looks like it's under. */
enum { ASPECT_FIT };
static int aspect_mode = ASPECT_FIT;
static const char *aspect_name(int m) { (void)m; return "fit"; }
int window_get_aspect(void) { return aspect_mode; }
void window_set_aspect(int mode) {   /* kept for callers: fit is forced */
	(void)mode; aspect_mode = ASPECT_FIT;
	settings_set_str("aspect", "fit"); settings_save();
}
int window_fullscreen_flag = -1;   /* (RECOMPLAUNCHER-01 L4) the game's --fullscreen 1 / --windowed 0 (main.c), -1 the setting */
static int fs_flag_pending;
int window_get_fullscreen(void) { return win && (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != 0; }
void window_set_fullscreen(int on) {
	if (win) SDL_SetWindowFullscreen(win, on != 0);
	settings_set_int("fullscreen", on != 0); settings_save();
}
/* the windowed window at n times the Vita's 960x544 (U9's "Window size": the menu's Display page; windowed only --
 * the same direct call on the window's thread as window_set_fullscreen) */
void window_set_size(int mult) {
	if (mult < 1 || mult > 4 || !win) return;
	SDL_SetWindowSize(win, 960 * mult, 544 * mult);
}
/* ---- wider aspect ratios (settings "aspect_ratio": native | 16:10 | 3:2 | 21:9 | 32:9 | window): the factor k the game's
 * horizontal view is widened by -- its camera hook (hooks.c, aspect_widen) builds the projection that
 * much wider into the same 960x544 frame, and the window shows that frame k times wider than native.
 * An explicit ratio may also be NARROWER than native (16:10, 3:2, 4:3: a taller window, the sides crop;
 * the window mode stays the old behaviour -- narrower than native: native, letterboxed).
 * Only for a game whose conf declares such a hook (RECOMP_ASPECT_HOOK=1 in its RUN_ENV): without one the
 * picture would only be stretched. 1 = native (960:544, 1.765:1). */
static volatile uint32_t win_pw, win_ph;   /* the swapchain's size in pixels, as the present loop last saw it */
int window_aspect_supported(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_ASPECT_HOOK"); v = e && *e == '1'; } return v; }
static volatile float aspect_k_applied = -1.0f; /* v77: present/HUD follow camera-applied k, never stretch */
static volatile int aspect_movie_native; /* v78: cutscene/USM present at original ratio, Hor+ gameplay only */
void window_aspect_set_movie_native(int on) { aspect_movie_native = on; }
/* v80: each captured frame slot carries its OWN present k + movie flag, tagged
 * when the frame is handed over (window_present_gpu / window_present). A
 * re-present (10 Hz), a framegen pending original and touch mapping all use
 * the shown frame's tag, never the live global -- so a movie<->Hor+ transition
 * can never re-shape a frame already captured, and the blend never spans one. */
static float slot_k[3] = {1.0f, 1.0f, 1.0f}; static int slot_movie[3];
static float cpu_k = 1.0f; static int cpu_movie;      /* the software (src_tex) frame's tag */
static volatile int shown_slot = -1;                  /* gshow mirror for touch mapping (-1: CPU frame) */
static void shown_tag(float *k, int *movie);          /* below, after present_k */
float window_aspect_present_k(void);
float window_aspect_desired(void) {
	if (!window_aspect_supported()) return 1.0f;
	static const char *env = (const char *)-1; if (env == (const char *)-1) env = getenv("RECOMP_ASPECT");   /* (read once: this runs per draw) */
	char b[16]; if (env) snprintf(b, sizeof b, "%s", env); else settings_str("aspect_ratio", "native", b, sizeof b);   /* RECOMP_ASPECT wins (headless tests) */
	const float native = 960.0f / 544.0f;
	float a = !strcmp(b, "21:9") ? 21.0f / 9.0f : !strcmp(b, "32:9") ? 32.0f / 9.0f
	        : !strcmp(b, "16:10") ? 16.0f / 10.0f : !strcmp(b, "3:2") ? 3.0f / 2.0f
	        : !strcmp(b, "4:3") ? 4.0f / 3.0f : 0;
	int explicit_ratio = a > 0;   /* only an explicit ratio may be narrower than native */
	if (!strcmp(b, "window") && win_pw && win_ph) a = (float)win_pw / (float)win_ph;
	float k = a > 0 ? a / native : 1.0f;
	if (!explicit_ratio && k < 1.02f) k = 1.0f;
	return k < 0.75f ? 0.75f : k > 2.5f ? 2.5f : k;
}
float window_aspect_widen(void) { float a = aspect_k_applied; return a > 0 ? a : window_aspect_desired(); }
float window_aspect_present_k(void) { return aspect_movie_native ? 1.0f : window_aspect_widen(); } /* v78 */
float window_aspect_apply_from_hook(void) { float k = window_aspect_desired(); aspect_k_applied = k; return k; }
void window_aspect_seed_applied(void) { aspect_k_applied = window_aspect_desired(); }
/* the visible source sub-rect (sx,sy,sw,sh: Pas shows it all, never cropped)
 * and where it lands in the window (dx,dy,dw,dh) -- source and window sizes in
 * any consistent unit (window points for mouse_to_touch's 960x544; actual texture pixels, which may
 * be render-scaled, for the present loop's blit): the aspect ratio is the same either way (960:544),
 * so both callers get the same rects as fractions of their own inputs. */
static void present_rect_ex(float ww, float wh, float sw, float sh, float k, int movie,
                          float *sx, float *sy, float *sw_out, float *sh_out,
                          float *dx, float *dy, float *dw, float *dh) {
	/* Pas (fit) always, movie included: the whole frame, letterboxed,
	 * shown k times wider than native under Hor+ -- never stretched,
	 * never cropped. (k is this frame's own tagged widen factor; a
	 * movie frame's k is 1, so it presents FIT at 16:9.) */
	(void)movie;   /* k already carries the movie tag (1 = FIT 16:9) */
	{
		/* Senran v37: Nelliel compared v20 (top) with v36 (bottom) and chose the
		 * v20 layout, so the v36 exact-16:9 base (dw 1920, dx 240 at 2400x1080)
		 * is reverted to the pre-v36/v20 native base 960:544 = 1.7647
		 * (dw 1905.9, dh 1080, dx 247.1 at 2400x1080). Hor+/explicit ratios
		 * (k != 1) were already on this base and are unchanged. Source rect
		 * stays the whole frame (sx 0, sw_out sw), as in v20. */
		float ew = sh * (960.0f / 544.0f) * k;   /* v80: this frame's own tagged k */   /* the picture's width at this height: its shape, not the frame's pixel ratio (gfx_gpu.c may render it wider) */
		float s = ww / ew < wh / sh ? ww / ew : wh / sh;
		*sx = 0; *sy = 0; *sw_out = sw; *sh_out = sh;
		*dw = ew * s; *dh = sh * s; *dx = (ww - *dw) * 0.5f; *dy = (wh - *dh) * 0.5f;
		/* v91: Hor+ FIT lands a fraction of a pixel short of full
		 * (dw 2399.99/2400 at 1.5x), so CAS's exact full-cover test
		 * failed every present (dontcare 34/7799 at 1.5x vs 85.7% at
		 * 2x) and a sub-pixel black edge remained. Snap within 1 px
		 * to exact full; letterbox/movie (dx 247.1) never snaps.
		 * Same rect for picture and touch (present_rect). */
		present_rect_snap_full(ww, wh, dx, dy, dw, dh);
	}
}
static void shown_tag(float *k, int *movie) {
	const int sl = shown_slot;
	if (sl >= 0 && sl < 3) { *k = slot_k[sl]; *movie = slot_movie[sl]; }
	else if (sl == -2) { *k = cpu_k; *movie = cpu_movie; }
	else { *k = window_aspect_present_k(); *movie = aspect_movie_native; }
}
static void present_rect(float ww, float wh, float sw, float sh,
                          float *sx, float *sy, float *sw_out, float *sh_out,
                          float *dx, float *dy, float *dw, float *dh) {
	float k; int movie; shown_tag(&k, &movie);   /* touch lands under the shown frame's own rect */
	present_rect_ex(ww, wh, sw, sh, k, movie, sx, sy, sw_out, sh_out, dx, dy, dw, dh);
}
/* the mouse (window points) as a front-panel position, through present_rect's own picture (Pas).
 * Outside the visible picture: 0, unless clamping a drag to its
 * edge. present_rect's source rect is in 960x544 "screen" points; the touch panel is exactly double
 * that in both axes (1920x1088), as the hardware's panel is to its screen. */
static int mouse_to_touch(float mx, float my, int clamp, int *tx, int *ty) {
	int w = 0, h = 0; SDL_GetWindowSize(win, &w, &h);
	if (w <= 0 || h <= 0) return 0;
	float sx, sy, sw, sh, dx, dy, dw, dh;
	present_rect((float)w, (float)h, 960.f, 544.f, &sx, &sy, &sw, &sh, &dx, &dy, &dw, &dh);
	float u = (mx - dx) / dw, v = (my - dy) / dh;
	if (!clamp && (u < 0 || u >= 1 || v < 0 || v >= 1)) return 0;
	u = u < 0 ? 0 : u > 0.9999f ? 0.9999f : u; v = v < 0 ? 0 : v > 0.9999f ? 0.9999f : v;
	float px = sx + u * sw, py = sy + v * sh;   /* a point in the 960x544 screen, inside the visible crop */
	*tx = (int)(px * 2.f); *ty = (int)(py * 2.f);
	return 1;
}

/* the inverse, for drawing a touch where it lands: a panel point (front coordinates; the rear panel's
 * are the same space) to window points */
static void touch_to_point(int tx, int ty, float *x, float *y) {
	int w = 0, h = 0; SDL_GetWindowSize(win, &w, &h);
	float sx, sy, sw, sh, dx, dy, dw, dh;
	present_rect((float)w, (float)h, 960.f, 544.f, &sx, &sy, &sw, &sh, &dx, &dy, &dw, &dh);
	*x = dx + (tx * 0.5f - sx) / sw * dw; *y = dy + (ty * 0.5f - sy) / sh * dh;
}

/* ---- the Controls page (read-only): what the mapping tables (kb_bind.h, pad_rows.h) don't show -- the look, the touch
 * panels (mouse_to_touch above, the touch cursor) and the motion sensor. Keep in sync with those if one changes. The host's
 * own hotkeys (F1, F2, F10, F12, Guide, R3, the menu bar) are overlay.cpp's shortcuts table: keep that in
 * sync with the event loop below. */
static const char *const ctrl_rows[][3] = {   /* (MAP-UI) catalog ids: what the mapping tables don't show -- the buttons are there */
	{"cr.look", "cr.look_kbm", "cr.look_pad"},
	{"cr.front", "cr.front_kbm", "cr.front_pad"},
	{"cr.rear", "cr.rear_kbm", "cr.rear_pad"},
	{"cr.motion", "cr.motion_kbm", "cr.motion_pad"},
};
int window_controls_count(void) { return (int)(sizeof ctrl_rows / sizeof ctrl_rows[0]); }
void window_controls_row(int i, const char **action, const char **key, const char **pad) {   /* (catalog ids: the menu translates them) */
	if (i < 0 || i >= window_controls_count()) { *action = *key = *pad = ""; return; }
	*action = ctrl_rows[i][0]; *key = ctrl_rows[i][1]; *pad = ctrl_rows[i][2];
}
int window_touch(int *x, int *y) { *x = touch_x; *y = touch_y; return touch_down; }
/* (UI-02d) the controller is the touch screen now: 1 the front panel, 2 the rear (the touch cursor's shoulder held), 0 not */
int window_touch_emulation(void) { return cur_mode; }
/* A game hook's word that the game wants a front-panel swipe now (Killzone: a brutal melee / interrogation gesture window):
 * with the mouse captured (keyboard + mouse), the left button then drags a touch instead of firing -- from the panel's
 * centre, moved by the mouse's motion -- so a quick drag lands inside the window. Without it a swipe meant Alt for the
 * cursor, finding the spot, then dragging, and the window was over (found in testing, 2026-10-19). Valid for 200 ms a call. */
static uint64_t gesture_hint_ns;
void window_touch_gesture_hint(void) { __atomic_store_n(&gesture_hint_ns, SDL_GetTicksNS(), __ATOMIC_RELAXED); }
/* (never in a PS TV layout: no touch screen there, and its prompts want the stick itself, which a swipe would have muted) */
extern int display_pstv_active(void);
static int gesture_wanted(void) { uint64_t t = __atomic_load_n(&gesture_hint_ns, __ATOMIC_RELAXED); return t && SDL_GetTicksNS() - t < 200000000ull && !display_pstv_active(); }
static int gesture_drag;   /* the left button is dragging a touch (gesture_wanted when it went down) */
/* ... and with a pad: while the window is open a flick of the right stick is a swipe that way -- a touch from the panel's centre
 * 450 points out over 80 ms (the stick muted for the game meanwhile). Pressing a bumper, moving the cursor and dragging with
 * Cross never fit a 0.8 s interrogation window (found in testing, 2026-10-20). Another flick needs the stick back near the centre. */
static volatile int flick_down, flick_x, flick_y;
static uint64_t gesture_t0;
/* A game hook's word that the game wants a two-finger twist now (Killzone: a valve or an explosive being planted -- two
 * touches anywhere on the front panel, turned by how much the line between them turns). The pad: each stick is a thumb
 * on the wheel -- its finger sits out from the panel's centre the way the stick points, so both sticks pushed apart and rolled
 * the same way turn the line between them (one stick rolled around the other at rest does too); the fingers are down while
 * either stick is out, and the game sees the sticks centred meanwhile. Keyboard + mouse: the left button grips (two fingers
 * either side of the centre) and dragging down turns them clockwise, up anticlockwise; the camera stays. Settled on this
 * design, 2026-10-20 (two cursors with a press held made rolling them around each other too fiddly). Valid for 200 ms a call. */
static uint64_t twist_hint_ns;
void window_touch_twist_hint(void) { __atomic_store_n(&twist_hint_ns, SDL_GetTicksNS(), __ATOMIC_RELAXED); }
static int twist_wanted(void) { uint64_t t = __atomic_load_n(&twist_hint_ns, __ATOMIC_RELAXED); return t && SDL_GetTicksNS() - t < 200000000ull && !display_pstv_active(); }   /* (nor this) */
static volatile int twist_down, twist_x[2], twist_y[2];
static int twist_drag, twist_pad;   /* the left button / the sticks hold the twist's fingers down */
static float twist_ang;             /* the left button's twist: radians, clockwise on the panel */
static void twist_place(float a) {  /* the left button's two fingers, 300 points either side of the centre at angle a */
	const int dx = (int)lroundf(cosf(a) * 300), dy = (int)lroundf(sinf(a) * 300);
	twist_x[0] = 960 - dx; twist_y[0] = 544 - dy; twist_x[1] = 960 + dx; twist_y[1] = 544 + dy;
}
/* every contact on a panel now (port 0 front, 1 rear), each with a key that stays the same while
 * it's held (display.c gives each new key a new report id): 1 the mouse, 2 / 3 the bumper cursors, 4 a flick,
 * 5 / 6 a twist, 10+n touchpad finger n, 20+n touchscreen finger n. Returns how many, at most `max`. */
static int last_touch_key[2];   /* the input behind each panel's latest contact (window_last_touch_key) */
int window_last_touch_key(int port) { return last_touch_key[port & 1]; }
int window_touch_contacts(int port, int *keys, int *xs, int *ys, int max) {
	int n = 0;
	#define ADD(k, x, y) do { if (n < max) { keys[n] = (k); xs[n] = (x); ys[n] = (y); n++; } } while (0)
	if (port == 0 && touch_down) ADD(1, touch_x, touch_y);
	if (port == 1 && mouse_rear_down) ADD(1, mouse_rear_x, mouse_rear_y);
	if (cur_down && cur_mode == port + 1) ADD(2, cur_x[port], cur_y[port]);
	if (cur_down && cur2_on && cur_mode == port + 1) ADD(3, cur2_x[port], cur2_y[port]);   /* (the second cursor: key 3) */
	if (port == 0 && flick_down) ADD(4, flick_x, flick_y);   /* (a right-stick flick's swipe: key 4) */
	if (port == 0 && twist_down) { ADD(5, twist_x[0], twist_y[0]); ADD(6, twist_x[1], twist_y[1]); }   /* (a twist's two fingers: keys 5, 6) */
	for (int i = 0; i < TP_FINGERS; i++) if (tp_down[i] && tp_port[i] == port) ADD(10 + i, tp_x[i], tp_y[i]);
	for (int i = 0; i < ST_FINGERS; i++) if ((st_down[i] || now_us() < st_release_us[i]) && st_port[i] == port) ADD(20 + i, st_x[i], st_y[i]);   /* (a touchscreen's fingers: keys 20+) */
	#undef ADD
	if (n && port >= 0 && port < 2) last_touch_key[port] = keys[0];
	return n;
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int touchpad_active(void) { for (int i = 0; i < TP_FINGERS; i++) if (tp_down[i]) return 1; return 0; }
/* everything gamepad touch holds, let go: the menu opened, or the pad went away */
static void gamepad_touch_release(void) {
	motion_pause();   /* (and the gyro: the next sample starts a fresh interval) */
	for (int i = 0; i < TP_FINGERS; i++) tp_down[i] = 0;
	cur_down = 0; cur_mode = 0; lb_held = rb_held = 0; ltrig_on = rtrig_on = 0; ptrig[0] = ptrig[1] = 0;
	cur2_on = 0; cur_used_l = cur_used_r = 0; cur_cross = cur_trig[0] = cur_trig[1] = 0; trig_touch[0] = trig_touch[1] = 0;
	osb_release();   /* (and a finger on an on-screen button) */
	twist_pad = 0; twist_down = twist_drag;
	mouse_rear_down = 0;
	for (int i = 0; i < ST_FINGERS; i++) { st_down[i] = 0; st_release_us[i] = 0; }   /* (and the screen's fingers: the menu takes the screen; v40: no ghost contact outlives it) */
	__atomic_store_n(&press_latch, 0, __ATOMIC_RELAXED);   /* v40: nor a latched press */
}
/* A touchscreen (SDL's direct touch devices: a laptop's or a handheld's screen; a trackpad's fingers stay the mouse, unless
 * RECOMP_TOUCH_ANY=1, which takes any touch device's, a Mac trackpad's included, as the screen's: a multi-touch test without a
 * touchscreen). Each finger is a contact of its own on the front panel where it lands on the picture (one on the bars touches
 * nothing), held as it moves (clamped to the picture's edge), the rear panel's instead when RB is held as it lands, as the
 * touchpad's are. Six at once, the front panel's own limit. */
static int touch_any(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_TOUCH_ANY") != 0; return v; }
#define SCRIPT_TOUCH_ID ((SDL_TouchID)0x6e746976)   /* finger_script's device */
/* RECOMP_FINGER_SCRIPT="frame:down|move|up:finger:x,y;..." (x, y 0-1 across the window): those finger events pushed into SDL's
 * queue at those frames, a touchscreen of their own -- screen_finger's test without one (the windowed loop: a window is needed) */
static void finger_script(void) {
	static const char *p = (const char *)1; if (p == (const char *)1) p = getenv("RECOMP_FINGER_SCRIPT");
	extern uint64_t display_frames(void);
	while (p && *p) {
		unsigned long long f; char kind[8]; unsigned id; float x = 0, y = 0;
		const int n = sscanf(p, "%llu:%7[a-z]:%u:%f,%f", &f, kind, &id, &x, &y);
		if (n < 3) { p = 0; break; }
		if (display_frames() < f) break;
		SDL_Event ev; SDL_zero(ev);
		ev.type = !strcmp(kind, "down") ? SDL_EVENT_FINGER_DOWN : !strcmp(kind, "up") ? SDL_EVENT_FINGER_UP : SDL_EVENT_FINGER_MOTION;
		ev.tfinger.touchID = SCRIPT_TOUCH_ID; ev.tfinger.fingerID = (SDL_FingerID)id + 1; ev.tfinger.x = x; ev.tfinger.y = y; ev.tfinger.pressure = 1;
		SDL_PushEvent(&ev);
		fprintf(stderr, "    finger script: frame %llu: %s finger %u at %.3f,%.3f\n", (unsigned long long)display_frames(), kind, id, x, y);
		p = strchr(p, ';'); if (p) p++;
	}
}
static int screen_touch_device(const SDL_Event *e) {   /* a touchscreen's finger (or the script's, or any with RECOMP_TOUCH_ANY) */
	return touch_any() || e->tfinger.touchID == SCRIPT_TOUCH_ID || SDL_GetTouchDeviceType(e->tfinger.touchID) == SDL_TOUCH_DEVICE_DIRECT;
}
/* v39/v41: a short tap that was really the Vita touchscreen (menu), held 120 ms so sceTouch sampling sees it;
 * a re-tap inside the hold reuses a contact slot instead of stacking (v40) */
static void vita_tap_touch(SDL_FingerID id, float mx, float my) {
	int tx, ty;
	if (!vita_touch_on || !mouse_to_touch(mx, my, 0, &tx, &ty)) return;
	int pick = -1;
	for (int i = 0; i < ST_FINGERS; i++) if (!st_down[i] && now_us() >= st_release_us[i]) { pick = i; break; }
	if (pick < 0) for (int i = 0; i < ST_FINGERS; i++) if (!st_down[i]) { pick = i; break; }
	if (pick < 0) return;
	st_id[pick] = id; st_port[pick] = 0; st_x[pick] = tx; st_y[pick] = ty; st_down[pick] = 0;
	st_down_us[pick] = now_us(); st_release_us[pick] = now_us() + 120000;
	if (getenv("RECOMP_LOG_TOUCH")) fprintf(stderr, "    touch tap: panel %d,%d (menu tap)\n", tx, ty);
}
/* (UI-01n) a finger on an on-screen button: held there until it lifts, never a touch on the panel. 1: the finger is (or
 * was, as it lifts) on one -- taken; 0: not theirs */
static int osb_finger(const SDL_Event *e, float mx, float my, int w, int h, int menu) {
	const int shown = window_osb_shown();
	if (osb_edit_on && shown && !overlay_dialog_active()) {   /* v39: drag ANY button (both modes) to a custom spot; saved per mode */
		if (edit_active && e->tfinger.fingerID == edit_id) {
			if (e->type == SDL_EVENT_FINGER_UP || e->type == SDL_EVENT_FINGER_CANCELED) { edit_active = 0; settings_save(); }
			else { char k[64], v[64]; snprintf(k, sizeof k, "osb_pos_%s_%s", osb_touch_mode_name(osb_touch_mode), osb_ctrl_name(edit_ctl));
				snprintf(v, sizeof v, "%.4f,%.4f", w > 0 ? mx / w : 0.5f, h > 0 ? my / h : 0.5f); settings_set_str(k, v); }
			return 1;
		}
		if (e->type == SDL_EVENT_FINGER_DOWN) {
			osb_layout_now(&osb_L, (float)w, (float)h, menu);
			const int c = osb_hit_edit(&osb_L, mx, my);   /* v51: camera area drags too */
			if (c >= 0 && c != OSB_MENU) { edit_active = 1; edit_id = e->tfinger.fingerID; edit_ctl = c; return 1; }
		}
	}
	if (osb_touch_mode == OSB_TOUCH_MOBILE && shown && !osb_edit_on && !overlay_dialog_active()) {   /* v41 floating joystick */
		if ((joy_pending || joy_active) && e->tfinger.fingerID == joy_id) {
			if (e->type == SDL_EVENT_FINGER_UP || e->type == SDL_EVENT_FINGER_CANCELED) {
				if (joy_pending && e->type == SDL_EVENT_FINGER_UP) vita_tap_touch(joy_id, joy_bx, joy_by);   /* a tap, not a drag: the menu touchscreen */
				joy_pending = joy_active = 0;
				for (int j = 0; j < ST_FINGERS; j++) if (osb_fdown[j] && osb_fid[j] == e->tfinger.fingerID) osb_fdown[j] = 0;
				osb_update(); return 1;
			}
			if (joy_pending) {
				float ddx = mx - joy_bx, ddy = my - joy_by;
				if (ddx * ddx + ddy * ddy < 24.0f * 24.0f) return 1;   /* still maybe a menu tap (finger jitter is not a drag) */
				joy_pending = 0; joy_active = 1;
				for (int j = 0; j < ST_FINGERS; j++) if (!osb_fdown[j]) { osb_fdown[j] = 1; osb_fid[j] = joy_id; osb_fctl[j] = OSB_LSTICK; osb_fx[j] = mx; osb_fy[j] = my; break; }
			} else for (int j = 0; j < ST_FINGERS; j++) if (osb_fdown[j] && osb_fid[j] == joy_id) { osb_fx[j] = mx; osb_fy[j] = my; }
			/* v110: base follow limit from the landing snapshot (fixed =
			 * landing point exactly, knob only moves; radius capped;
			 * free follows). Snapshot is read fresh at finger-down, so
			 * an in-game/launcher change applies on the next touch even
			 * if the menu-close reload was missed (v109 video bug:
			 * Tetap/Radius shown but base still followed like Bebas). */
			osb_joy_base(joy_follow, joy_hx, joy_hy, mx, my, joy_ring_r, joy_unit, &joy_bx, &joy_by);
			if (joy_bx < joy_ring_r) joy_bx = joy_ring_r; if (joy_by < joy_ring_r) joy_by = joy_ring_r;
			if (w > 0 && joy_bx > w - joy_ring_r) joy_bx = w - joy_ring_r;
			if (h > 0 && joy_by > h - joy_ring_r) joy_by = h - joy_ring_r;
			osb_update(); return 1;
		}
		if (e->type == SDL_EVENT_FINGER_DOWN && !joy_pending && !joy_active) {
			osb_layout_now(&osb_L, (float)w, (float)h, menu);
			const int c = osb_hit(&osb_L, mx, my);
			if (osb_finger_route_ex(osb_touch_mode, camera_area, shown, c, 1, mx, my, (float)w, (float)h, !osb_L.c[OSB_LSTICK].disabled) == OSB_ROUTE_JOYSTICK) {   /* v108 route: buttons keep priority; free left area = joystick */
				joy_pending = 1; joy_id = e->tfinger.fingerID;
				joy_ring_r = osb_L.c[OSB_LSTICK].w * 0.5f; joy_unit = osb_L.unit;
				/* v110: fresh read at landing (persisted value, in-game or
				 * launcher) + landing clamped once so a fixed base never
				 * shifts during the drag, not even at a screen edge. */
				{ char m[16]; analog_follow = osb_analog_follow_parse(settings_str("analog_follow", "fixed", m, sizeof m)); }
				joy_follow = analog_follow;
				{ static int said_follow = -1;
				  if (joy_follow != said_follow) { said_follow = joy_follow;
					fprintf(stderr, "    controls: analog_follow %s (applied at joystick landing)\n", osb_analog_follow_name(joy_follow)); } }
				joy_hx = mx; joy_hy = my;
				if (joy_hx < joy_ring_r) joy_hx = joy_ring_r; if (joy_hy < joy_ring_r) joy_hy = joy_ring_r;
				if (w > 0 && joy_hx > w - joy_ring_r) joy_hx = w - joy_ring_r;
				if (h > 0 && joy_hy > h - joy_ring_r) joy_hy = h - joy_ring_r;
				joy_bx = joy_hx; joy_by = joy_hy; osb_touch_last = 1; return 1;
			}
		}
	}
	if (e->type == SDL_EVENT_FINGER_DOWN) osb_touch_last = 1;   /* (auto: from the next frame on they show; this finger is the game's) */
	for (int j = 0; j < ST_FINGERS; j++) if (osb_fdown[j] && osb_fid[j] == e->tfinger.fingerID) {
		if (e->type == SDL_EVENT_FINGER_UP || e->type == SDL_EVENT_FINGER_CANCELED) {
			osb_fdown[j] = 0;
			if (menu && osb_fctl[j] == OSB_MENU && e->type == SDL_EVENT_FINGER_UP) {
				osb_layout_now(&osb_L, (float)w, (float)h, menu);
				if (osb_inside(&osb_L.c[OSB_MENU], mx, my, 0)) overlay_open();
			}
		} else {
			osb_fx[j] = mx; osb_fy[j] = my;
			if (osb_fctl[j] >= OSB_TRIANGLE && osb_fctl[j] <= OSB_SQUARE) { const int c = osb_hit(&osb_L, mx, my); if (c >= OSB_TRIANGLE && c <= OSB_SQUARE) osb_fctl[j] = c; }   /* (slid onto another face button) */
		}
		osb_update(); return 1;
	}
	if (e->type == SDL_EVENT_FINGER_DOWN && shown) {
		osb_layout_now(&osb_L, (float)w, (float)h, menu);
		const int c = osb_hit(&osb_L, mx, my);
		if (c >= 0) for (int j = 0; j < ST_FINGERS; j++) if (!osb_fdown[j]) {
			osb_fdown[j] = 1; osb_fid[j] = e->tfinger.fingerID; osb_fctl[j] = c; osb_fx[j] = mx; osb_fy[j] = my;
			osb_update(); return 1;
		}
	}
	return 0;
}
/* (SAVEDLG-TOUCH) while an overlay dialog has the input (overlay_dialog_active: the save dialog, the IME card), the on-screen
 * buttons are its controller: what they press goes to the overlay as SDL gamepad events (osb_pad.h), the way a real pad's
 * do. A finger elsewhere is ImGui's pointer there (SDL's touch mouse), so a row or a button can still be tapped. */
static OsbPadFed osb_dlg_fed;
static void osb_dlg_button(int button, int down) {
	SDL_Event ev; SDL_zero(ev); ev.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
	ev.gbutton.button = (Uint8)button; ev.gbutton.down = down != 0; overlay_process_event(&ev);
}
static void osb_dlg_axis(int axis, int value) {
	SDL_Event ev; SDL_zero(ev); ev.type = SDL_EVENT_GAMEPAD_AXIS_MOTION; ev.gaxis.axis = (Uint8)axis; ev.gaxis.value = (Sint16)value;
	overlay_process_event(&ev);
}
static void osb_dlg_feed(void) { osb_pad_feed(&osb_dlg_fed, osb_buttons, osb_stick_on[0], osb_sv[0], osb_sv[1], osb_dlg_button, osb_dlg_axis); }
/* v123: once per window loop, only while a macro sequence runs: step 2 must
 * fire at the delay even with the finger still down and no SDL event, and a
 * tap's step 2 must end after its hold. Inactive = two flag reads. */
static void osb_macro_tick(void) {
	if (!macro_seq_frantic.active && !macro_seq_aerial.active) return;
	osb_update();
	if (overlay_dialog_active()) osb_dlg_feed();
}
static void dialog_finger(const SDL_Event *e) {
	if (!screen_touch_device(e)) return;
	int w = 0, h = 0; SDL_GetWindowSize(win, &w, &h);
	if (osb_finger(e, e->tfinger.x * (float)w, e->tfinger.y * (float)h, w, h, 0)) osb_dlg_feed();
}
/* SDL's touch mouse (the first finger as the pointer) over a shown on-screen button: that press is the button's, not a
 * click on the dialog under it */
static int dialog_touch_mouse_on_osb(const SDL_Event *e) {
	float x, y;
	if (e->type == SDL_EVENT_MOUSE_MOTION && e->motion.which == SDL_TOUCH_MOUSEID) { x = e->motion.x; y = e->motion.y; }
	else if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN && e->button.which == SDL_TOUCH_MOUSEID) { x = e->button.x; y = e->button.y; }
	else return 0;
	if (!window_osb_shown()) return 0;
	int w = 0, h = 0; SDL_GetWindowSize(win, &w, &h);
	OsbLayout L; osb_layout_now(&L, (float)w, (float)h, 0);
	return osb_hit(&L, x, y) >= 0;
}
static void screen_finger(const SDL_Event *e) {
	if (!screen_touch_device(e)) return;
	int w = 0, h = 0; SDL_GetWindowSize(win, &w, &h);
	const float mx = e->tfinger.x * (float)w, my = e->tfinger.y * (float)h;   /* (SDL's finger positions: 0-1 across the window) */
	if (osb_finger(e, mx, my, w, h, OSB_PLATFORM_MENU && !overlay_intro_up())) return;
	if (!osb_edit_on) {   /* v108: a free finger's swipe drives the right stick (camera) by camera_area; edit mode drags buttons instead. Menu/dialog fingers never reach here (dispatch above). */
		if (cam_active && e->tfinger.fingerID == cam_id) {
			if (e->type == SDL_EVENT_FINGER_UP || e->type == SDL_EVENT_FINGER_CANCELED) { cam_active = 0; cam_sv[0] = cam_sv[1] = 128; }
			else { float dx = (mx - cam_lx) * 4.0f * camera_sens, dy = (my - cam_ly) * 4.0f * camera_sens;
				cam_sv[0] = (uint8_t)(128 + (dx < -127 ? -127 : dx > 127 ? 127 : (int)dx));
				cam_sv[1] = (uint8_t)(128 + (dy < -127 ? -127 : dy > 127 ? 127 : (int)dy));
				cam_lx = mx; cam_ly = my; cam_us = now_us(); }
			return;
		}
		if (cam_pending && e->tfinger.fingerID == cam_id) {   /* v39: tap in camera area = Vita front touch (menu); drag = camera */
			if (e->type == SDL_EVENT_FINGER_UP || e->type == SDL_EVENT_FINGER_CANCELED) {
				cam_pending = 0;
				if (e->type == SDL_EVENT_FINGER_UP) vita_tap_touch(e->tfinger.fingerID, cam_px, cam_py);
				return;
			}
			float ddx = mx - cam_px, ddy = my - cam_py;
			if (ddx * ddx + ddy * ddy < 24.0f * 24.0f) return;   /* tap jitter, not camera drag */
			cam_pending = 0; cam_active = 1; cam_lx = mx; cam_ly = my; cam_sv[0] = cam_sv[1] = 128; cam_us = now_us(); return;
		}
		if (e->type == SDL_EVENT_FINGER_DOWN) {   /* v108: route the landing finger; tap = Vita touch, drag = camera */
			const int shown = window_osb_shown();
			int hit = -1;
			if (shown) { osb_layout_now(&osb_L, (float)w, (float)h, OSB_PLATFORM_MENU && !overlay_intro_up()); hit = osb_hit(&osb_L, mx, my); }
			if (osb_finger_route_ex(osb_touch_mode, camera_area, shown, hit, !joy_pending && !joy_active, mx, my, (float)w, (float)h, !osb_L.c[OSB_LSTICK].disabled) == OSB_ROUTE_CAMERA) {
				cam_pending = 1; cam_id = e->tfinger.fingerID; cam_px = mx; cam_py = my; return;
			}
		}
	}
	int k = -1, free_k = -1;
	int hold_k = -1;
	for (int i = 0; i < ST_FINGERS; i++) { if (st_down[i] && st_id[i] == e->tfinger.fingerID) k = i; else if (!st_down[i] && now_us() >= st_release_us[i] && free_k < 0) free_k = i; else if (!st_down[i] && hold_k < 0) hold_k = i; }
	if (free_k < 0) free_k = hold_k;   /* v40: a re-tap inside the 120 ms hold reuses that contact instead of stacking a second one at the same spot */
	if (e->type == SDL_EVENT_FINGER_UP || e->type == SDL_EVENT_FINGER_CANCELED) { if (k >= 0) { st_down[k] = 0; uint64_t hold = st_down_us[k] + 120000; st_release_us[k] = now_us() > hold ? now_us() : hold; } return; }
	int tx, ty;
	if (k < 0) {   /* a new finger (a motion of one that landed on the bars is ignored) */
		if (e->type != SDL_EVENT_FINGER_DOWN || free_k < 0 || !vita_touch_on || !mouse_to_touch(mx, my, 0, &tx, &ty)) return;
		k = free_k; st_id[k] = e->tfinger.fingerID; st_port[k] = rb_held; st_down_us[k] = now_us(); st_release_us[k] = 0;
	} else if (!mouse_to_touch(mx, my, 1, &tx, &ty)) return;
	st_x[k] = tx; st_y[k] = st_port[k] ? clampi(ty, REAR_Y0, REAR_Y1) : ty;
	st_down[k] = 1;
}

int window_active(void) { return active; }
/* (local-forkport2) gfx_gpu.c asks whether the GPU frame is presented directly: always here -- Tzeentchnet's SDL renderer
 * presentation backend (aae1d93), whose software path answers 0, is not taken over */
int window_gpu_direct_present(void) { return 1; }

static SDL_GPUDevice *gpu;
void *window_gpu_device(void) { return gpu; }   /* for a future gfx_gpu.c */
void *window_handle(void) { return win; }

/* ---- audio: an SDL audio stream per Vita output port, bound to the default playback device.
 * Output queues the samples and blocks while more than a few buffers wait, so the game is paced
 * by the sound card as on the hardware */
static SDL_AudioStream *streams[8];
static uint32_t afreq[8], achan[8];
static int adev_frames[8];   /* each port's device buffer, in the port's sample frames (0: unknown -- the pacing keeps its old margin) */
static int nstreams;   /* slots ever used; a slot below it with no stream was released (audio_close) */
static int av_applied[8];   /* (defined with its initialiser below, at the A/V sync) */
static int av_last_extra[8] = {-1, -1, -1, -1, -1, -1, -1, -1};   /* the delay bytes last applied per port (audio_output's pad rule) */

/* ---- Senran v102 Cubeb backend (setting audio_backend: 0 SDL, 1 Cubeb;
 * RECOMP_AUDIO_BACKEND=sdl|cubeb wins). Cubeb/AAudio callback pulls from a
 * per-port ring of REAL samples only: no silence top-up, no banking, no
 * tail replay (the v101 splice/banking hurt present rhythm on T612:
 * repeat 862 vs 97). Only a callback that finds the ring short fills its
 * own remainder. Any Cubeb failure falls back to the exact SDL v6 path.
 * v103 tuning from the v102 T612 log (20 ms stream latency, 60 ms bank,
 * 225 short callbacks, crackle less severe but present): setting
 * audio_latency 0 Rendah 20/60 (default fresh sejak 2026-12-22,
 * SDL low latency: backend default 0 + latency default 0, nilai
 * tersimpan dihormati), 1 Seimbang 40/90,
 * 2 Stabil 40/120 (Reset ke Lowest writes it); RECOMP_AUDIO_LATENCY wins.
 * Profil latency hanya jalur Cubeb; SDL hint 256 frame di audio_open.
 * Shortfall tails fade out and the resume fades in (~5 ms, real samples
 * only), producer waits with 20 ms hysteresis in <=20 ms slices, and a
 * 5 s stats line logs short calls/frames, ring min/median and wait. */
static int audio_latency_mode(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("RECOMP_AUDIO_LATENCY");
		v = e && *e ? atoi(e) : settings_int("audio_latency", 0); /* default Rendah fresh; tersimpan menang */
		if (v < 0) v = 0; if (v > 2) v = 2;
	}
	return v;
}
static int audio_backend_cubeb(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("RECOMP_AUDIO_BACKEND");
		if (e && *e) v = !strcmp(e, "cubeb") || !strcmp(e, "1");
		else v = settings_int("audio_backend", 0) != 0; /* default SDL fresh; tersimpan menang */
#ifndef RECOMP_CUBEB
		v = 0;
#endif
	}
	return v;
}
#ifdef RECOMP_CUBEB
typedef struct {
	cubeb_stream *stream;
	AudioRing ring;
	uint8_t *ring_buf;
	pthread_mutex_t mu;
	pthread_cond_t cond;
	volatile float gain;
	volatile int stopping;
	uint32_t freq, channels, latency_frames, bank_ms;
	uint64_t cb_calls, cb_short_frames, cb_short_calls;
	uint32_t fade_in_left;   /* frames of resume fade still owed */
	int started;      /* first real buffer seen: shortfalls before it are not underruns */
	/* v103 stats, sampled in the callback / producer, logged every 5 s */
	uint32_t occ_hist[16];   /* ring occupancy after read, 10 ms buckets */
	uint32_t occ_min_ms, occ_samples;
	uint64_t prod_wait_us, prod_waits;
	uint64_t log_us, log_short_calls, log_short_frames, log_wait_us;
} CubebPort;
static cubeb *cubeb_ctx;
static CubebPort *cubeb_ports[8];
static long cubeb_data_cb(cubeb_stream *stm, void *user, const void *in, void *out, long nframes) {
	(void)stm; (void)in;
	CubebPort *cp = user;
	thread_place_audio_host("Cubeb audio callback");   /* v112 Dynamic: once per callback thread, big minus aq + nice -16 */
	uint32_t channels = cp->channels ? cp->channels : 2;
	uint32_t frame = channels * 2;
	uint32_t want = (uint32_t)nframes * frame;
	pthread_mutex_lock(&cp->mu);
	uint32_t got = audio_ring_read(&cp->ring, out, want);
	cp->cb_calls++;
	int shortfall = got < want;
	if (shortfall) {
		memset((uint8_t *)out + got, 0, want - got);
		if (cp->started) { cp->cb_short_calls++; cp->cb_short_frames += (want - got) / frame; }
	}
	if (cp->started && cp->freq) {
		uint32_t occ_ms = (uint32_t)((uint64_t)cp->ring.len * 1000 / ((uint64_t)cp->freq * frame));
		uint32_t b = occ_ms / 10; if (b > 15) b = 15;
		cp->occ_hist[b]++; cp->occ_samples++;
		if (!cp->occ_samples || occ_ms < cp->occ_min_ms) cp->occ_min_ms = occ_ms;
	}
	pthread_cond_signal(&cp->cond);
	pthread_mutex_unlock(&cp->mu);
	uint32_t got_frames = got / frame;
	/* v103: shape the edges of a shortfall so it does not click -- fade the
	 * real tail out into the silence, fade the resume back in. No samples
	 * are invented; only gains on real audio change. */
	uint32_t fade = cp->freq ? cp->freq * 5 / 1000 : 240;
	if (cp->fade_in_left && got_frames)
		cp->fade_in_left = audio_fade_in_head((int16_t *)out, got_frames, channels, cp->fade_in_left);
	if (shortfall && got_frames) {
		audio_fade_out_tail((int16_t *)out, got_frames, channels, fade);
		cp->fade_in_left = fade;
	} else if (shortfall) cp->fade_in_left = fade;
	float g = cp->gain;
	if (g != 1.0f) {
		int16_t *sm = out; uint32_t n = want / 2;
		for (uint32_t i = 0; i < n; i++) {
			float v = sm[i] * g;
			sm[i] = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
		}
	}
	return nframes;
}
static void cubeb_state_cb(cubeb_stream *stm, void *user, cubeb_state state) { (void)stm; (void)user; (void)state; }
static int cubeb_open_port(int slot, uint32_t freq, uint32_t channels, uint32_t samples) {
	if (!cubeb_ctx) {
		if (cubeb_init(&cubeb_ctx, "Senran Kagura", "aaudio") != CUBEB_OK || !cubeb_ctx) {
			fprintf(stderr, "    audio: Cubeb init failed, falling back to SDL\n");
			cubeb_ctx = NULL; return 0;
		}
		fprintf(stderr, "    audio backend: Cubeb (%s)\n", cubeb_get_backend_id(cubeb_ctx));
	}
	CubebPort *cp = calloc(1, sizeof *cp);
	if (!cp) return 0;
	uint32_t cap = freq * channels * 2 / 2; /* 500 ms of real audio */
	if (cap < 65536) cap = 65536;
	cp->ring_buf = malloc(cap);
	if (!cp->ring_buf) { free(cp); return 0; }
	audio_ring_init(&cp->ring, cp->ring_buf, cap);
	pthread_mutex_init(&cp->mu, NULL);
	pthread_cond_init(&cp->cond, NULL);
	cp->gain = 1.0f;
	cp->freq = freq; cp->channels = channels;
	cp->bank_ms = (uint32_t)audio_latency_profile(audio_latency_mode()).bank_ms;
	cp->occ_min_ms = 0xFFFFFFFFu;
	cubeb_stream_params spec = { .format = CUBEB_SAMPLE_S16LE, .rate = freq,
		.channels = channels, .layout = CUBEB_LAYOUT_UNDEFINED, .prefs = CUBEB_STREAM_PREF_NONE };
	uint32_t min_latency = 0;
	cubeb_get_min_latency(cubeb_ctx, &spec, &min_latency);
	if (!min_latency) min_latency = samples ? samples : 256;
	uint32_t latency = audio_latency_frames(freq, audio_latency_mode(), min_latency);
	cp->latency_frames = latency;
	cubeb_ports[slot] = cp; /* callback finds channels via achan[slot] (set by caller first) */
	if (cubeb_stream_init(cubeb_ctx, &cp->stream, "Senran audio out", NULL, NULL, NULL,
			&spec, latency, cubeb_data_cb, cubeb_state_cb, cp) != CUBEB_OK || !cp->stream) {
		/* v103: a device may refuse the tuned latency; retry once at its
		 * minimum before giving up to SDL. */
		cp->stream = NULL;
		if (latency != min_latency && cubeb_stream_init(cubeb_ctx, &cp->stream, "Senran audio out", NULL, NULL, NULL,
				&spec, min_latency, cubeb_data_cb, cubeb_state_cb, cp) == CUBEB_OK && cp->stream) {
			fprintf(stderr, "    audio cubeb port %d: latency %u refused, using minimum %u frames\n", slot + 1, latency, min_latency);
			latency = min_latency; cp->latency_frames = latency;
		} else {
		fprintf(stderr, "    audio: Cubeb stream init failed (port %d), falling back to SDL\n", slot + 1);
		cubeb_ports[slot] = NULL;
		pthread_mutex_destroy(&cp->mu); pthread_cond_destroy(&cp->cond);
		free(cp->ring_buf); free(cp); return 0;
		}
	}
	if (cubeb_stream_start(cp->stream) != CUBEB_OK) {
		fprintf(stderr, "    audio: Cubeb stream start failed (port %d), falling back to SDL\n", slot + 1);
		cubeb_stream_destroy(cp->stream);
		cubeb_ports[slot] = NULL;
		pthread_mutex_destroy(&cp->mu); pthread_cond_destroy(&cp->cond);
		free(cp->ring_buf); free(cp); return 0;
	}
	fprintf(stderr, "    audio cubeb port %d: %u Hz %u ch latency %u frames (%u ms, min %u) bank %u ms mode %d ring %u KiB\n",
		slot + 1, freq, channels, latency, freq ? latency * 1000 / freq : 0, min_latency,
		cp->bank_ms, audio_latency_mode(), cap >> 10);
	return 1;
}
static void cubeb_close_port(int slot) {
	CubebPort *cp = cubeb_ports[slot];
	if (!cp) return;
	cubeb_ports[slot] = NULL;
	cp->stopping = 1;
	pthread_mutex_lock(&cp->mu); pthread_cond_broadcast(&cp->cond); pthread_mutex_unlock(&cp->mu);
	if (cp->stream) { cubeb_stream_stop(cp->stream); cubeb_stream_destroy(cp->stream); }
	fprintf(stderr, "    audio cubeb port %d close: callbacks %llu short %llu calls / %llu frames, producer wait %.1f ms in %llu waits, ring min %u ms\n",
		slot + 1, (unsigned long long)cp->cb_calls,
		(unsigned long long)cp->cb_short_calls, (unsigned long long)cp->cb_short_frames,
		cp->prod_wait_us / 1000.0, (unsigned long long)cp->prod_waits,
		cp->occ_min_ms == 0xFFFFFFFFu ? 0 : cp->occ_min_ms);
	pthread_mutex_destroy(&cp->mu); pthread_cond_destroy(&cp->cond);
	free(cp->ring_buf); free(cp);
}
#endif /* RECOMP_CUBEB */
int audio_open(uint32_t freq, uint32_t channels, uint32_t samples) {
	/* (HLE-PORT-01) the first free stream slot: a released port's slot is taken again */
	int slot = 0;
#ifdef RECOMP_CUBEB
	while (slot < nstreams && (streams[slot] || cubeb_ports[slot])) slot++;
#else
	while (slot < nstreams && streams[slot]) slot++;
#endif
	if (!active || slot >= 8) return 0;
#ifdef RECOMP_CUBEB
	if (audio_backend_cubeb()) {
		afreq[slot] = freq; achan[slot] = channels;
		if (cubeb_open_port(slot, freq, channels, samples)) {
			av_applied[slot] = -1; av_last_extra[slot] = -1;
			if (slot == nstreams) nstreams++;
			return slot + 1;
		}
	}
#endif
	if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) return 0;
	SDL_AudioSpec want = {SDL_AUDIO_S16, (int)channels, (int)freq};
	/* the device's own buffer, in sample frames (before the first stream opens it): small, so what the
	 * game hears as "played" is close to what the speakers play (RECOMP_AUDIO_FRAMES overrides) */
	if (!nstreams) SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, getenv("RECOMP_AUDIO_FRAMES") ? getenv("RECOMP_AUDIO_FRAMES") : "256");
	SDL_AudioStream *s = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &want, 0, 0);
	if (!s) { fprintf(stderr, "    audio: no playback device (%s, driver %s): the game runs silent\n", SDL_GetError(), SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "none"); return 0; }
	SDL_ResumeAudioStreamDevice(s);
	{	/* the device the stream landed on: its real buffer (the hint is a request) -- the pacing keeps one ahead (audio_pace.h) */
		SDL_AudioSpec ds; int frames = 0;
		if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(s), &ds, &frames)) {
			/* in the stream's own format: the device's frames at the device's rate, as many at the port's rate */
			adev_frames[slot] = ds.freq > 0 ? (int)((int64_t)frames * (int64_t)freq / ds.freq) : frames;
			if (getenv("RECOMP_AUDIO_PAD_LOG")) fprintf(stderr, "    audio device for port %d: %d Hz, %d ch, %d sample frames per buffer\n", slot + 1, ds.freq, ds.channels, frames);
		}
	}
	{ static int said; if (!said && thread_place_dynamic_on()) { said = 1;
		fprintf(stderr, "    place: SDL audio callback thread not identifiable (push stream, no callback): Dynamic audio priority not applied to it; CRI threads still protected\n"); } }
	streams[slot] = s; afreq[slot] = freq; achan[slot] = channels; av_applied[slot] = -1; av_last_extra[slot] = -1;
	if (slot == nstreams) nstreams++;
	return slot + 1;   /* 1-based handle; 0 means "failed to open" to callers */
}
/* (HLE-PORT-01) sceAudioOutReleasePort: the port's stream closes and its slot is free for the next open */
void audio_close(int dev) {
	if (dev < 1 || dev > nstreams) return;
#ifdef RECOMP_CUBEB
	if (cubeb_ports[dev - 1]) { cubeb_close_port(dev - 1); return; }
#endif
	if (!streams[dev - 1]) return;
	SDL_DestroyAudioStream(streams[dev - 1]); streams[dev - 1] = NULL;
}
/* ---- automatic A/V sync: the audio held back so that sound and picture of one moment of game time come
 * out together, from measured terms (no per-game or per-frame-rate tuning):
 *   picture: the game's update -> its flip (about one flip interval, display.c) + the flip -> this
 *            window's submit (measured in the present loop) + the compositor and scan-out (1.5 display
 *            refreshes, the one estimated term)
 *   sound:   each port's own queue ahead of the new buffer + the device buffer (measured per buffer)
 * delay = picture - sound + a small bias toward late sound (people notice sound early ~3x sooner than
 * late; RECOMP_AV_BIAS_MS, default 10) + "audio_sync_trim_ms" (-100..100, settings.ini only, per game). Uncharted's cutscene dialogue ran ~47 ms ahead of the mouths with
 * none, and the right fixed value moved with the frame rate (2026-10-09). */
static volatile float av_video_ms = 25.0f;   /* flip -> submit + compositor, averaged (the present loop) */
static float av_audio_ms[8] = {10, 10, 10, 10, 10, 10, 10, 10};
static int av_applied[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
int window_audio_auto_delay_ms(void) { return av_applied[0] < 0 ? 0 : av_applied[0]; }
static int av_auto_delay(int port) {
	extern float display_frame_period_ms(void);
	static float bias = -1; if (bias < 0) bias = getenv("RECOMP_AV_BIAS_MS") ? (float)atof(getenv("RECOMP_AV_BIAS_MS")) : 10.0f;
	float trim = (float)settings_int("audio_sync_trim_ms", 0);   /* settings.ini's fine-tune: the constant part no measurement covers (compositor, speakers, a game's pipeline depth) */
	/* Senran/Mali fix: when the frame rate collapses, the measured flip period and flip->submit
	 * time grow to hundreds of ms. Feeding those raw values into the delay made the queue grow
	 * past 200 ms and repeatedly padded it with silence (audible gaps), without improving sync:
	 * at that point the picture itself is already late. Cap each measured term at a nominal
	 * 30 fps pipeline and the total delay at 90 ms. */
	float period = display_frame_period_ms(); if (period > 50.0f) period = 50.0f;
	float video = av_video_ms; if (video > 50.0f) video = 50.0f;
	float target = period + video - av_audio_ms[port] + bias + trim;
	if (target < 0) target = 0; if (target > 90) target = 90;
	static float last_trim[8] = {-1e9f, -1e9f, -1e9f, -1e9f, -1e9f, -1e9f, -1e9f, -1e9f};
	int moved = trim != last_trim[port]; last_trim[port] = trim;   /* the fine-tune moved: apply it at once, whatever the size */
	if (moved || av_applied[port] < 0 || target - (float)av_applied[port] > 5 || (float)av_applied[port] - target > 5) av_applied[port] = (int)(target + 0.5f);   /* else 5 ms hysteresis: each change is a small skip */
	return av_applied[port];
}
/* v101 splice state: previous buffer tail per port (s16, <=8 channels) */
static int16_t audio_tail[8][AUDIO_SPLICE_TAIL_FRAMES * 8];
static int audio_tail_frames[8], audio_fade_next[8];

#ifdef RECOMP_CUBEB
static void cubeb_output(int dev, const void *buf, uint32_t bytes) {
	CubebPort *cp = cubeb_ports[dev - 1];
	if (!cp) return;
	if (overlay_game_paused()) {
		pthread_mutex_lock(&cp->mu); audio_ring_clear(&cp->ring);
		cp->fade_in_left = cp->freq ? cp->freq * 5 / 1000 : 240;
		pthread_mutex_unlock(&cp->mu);
		int b = sched_block_begin();
		while (overlay_game_paused() && !cp->stopping) SDL_Delay(5);
		if (b) sched_block_end();
		return;
	}
	float vol = getenv("RECOMP_VOLUME") ? (float)atof(getenv("RECOMP_VOLUME")) : (float)settings_float("volume", 1.0);
	if (vol < 0) vol = 0; if (vol > 1) vol = 1;
	cp->gain = vol;
	uint32_t frame = (cp->channels ? cp->channels : achan[dev - 1]) * 2;
	if (!frame || !cp->freq) return;
	/* v103 pace: bank target from the latency profile (60/90/120 ms) with
	 * 20 ms hysteresis and <=20 ms write slices. v102 waited only while
	 * over target, then burst a whole guest buffer in at once; the guest
	 * audio thread now wakes on callback boundaries and tops the bank up
	 * in bounded slices, so production is steadier without any invented
	 * samples. The callback drains in real time, clocking the guest. */
	uint32_t bps_ms = cp->freq * frame / 1000;              /* bytes per ms */
	uint32_t high = bps_ms * cp->bank_ms;
	uint32_t slice = bps_ms * 20;
	uint32_t low = high > slice ? high - slice : high / 2;
	const uint8_t *src = buf; uint32_t left = bytes;
	int b = sched_block_begin();
	while (left && !cp->stopping) {
		pthread_mutex_lock(&cp->mu);
		if (cp->ring.len > high) {
			uint64_t w0 = now_us();
			while (cp->ring.len > low && !cp->stopping && !overlay_game_paused()) {
				struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
				ts.tv_nsec += 5000000; if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
				pthread_cond_timedwait(&cp->cond, &cp->mu, &ts);
			}
			cp->prod_wait_us += now_us() - w0; cp->prod_waits++;
		}
		uint32_t room = high + slice > cp->ring.len ? high + slice - cp->ring.len : 0;
		uint32_t n = left < slice ? left : slice;
		if (n > room) n = room;
		uint32_t w = n ? audio_ring_write(&cp->ring, src, n) : 0;
		if (w) cp->started = 1;
		uint64_t shorts = cp->cb_short_calls;
		pthread_mutex_unlock(&cp->mu);
		src += w; left -= w;
		if (!w) { uint64_t w0 = now_us(); SDL_Delay(1); cp->prod_wait_us += now_us() - w0; }
		if (!left) {
			uint32_t ms = 0;
			for (int i = 0; i < nstreams; i++) {
				if (cubeb_ports[i]) {
					pthread_mutex_lock(&cubeb_ports[i]->mu);
					uint32_t bps = achan[i] * 2 * (afreq[i] / 1000);
					if (bps) ms += cubeb_ports[i]->ring.len / bps;
					pthread_mutex_unlock(&cubeb_ports[i]->mu);
				} else if (streams[i]) {
					uint32_t bps = achan[i] * 2 * (afreq[i] / 1000);
					if (bps) ms += (uint32_t)SDL_GetAudioStreamQueued(streams[i]) / bps;
				}
			}
			metrics_set_audio(ms, (uint32_t)nstreams, (uint32_t)shorts);
			/* v103: one stats line / 5 s so the phone log proves or refutes
			 * the tuning without needing a clean port close. */
			uint64_t now = now_us();
			if (!cp->log_us) cp->log_us = now;
			else if (now - cp->log_us >= 5000000) {
				pthread_mutex_lock(&cp->mu);
				uint32_t hist[16]; memcpy(hist, cp->occ_hist, sizeof hist);
				memset(cp->occ_hist, 0, sizeof cp->occ_hist);
				uint32_t samples = cp->occ_samples; cp->occ_samples = 0;
				uint32_t occ_min = cp->occ_min_ms; cp->occ_min_ms = 0xFFFFFFFFu;
				uint64_t d_short = cp->cb_short_calls - cp->log_short_calls;
				uint64_t d_frames = cp->cb_short_frames - cp->log_short_frames;
				uint64_t d_wait = cp->prod_wait_us - cp->log_wait_us;
				cp->log_short_calls = cp->cb_short_calls;
				cp->log_short_frames = cp->cb_short_frames;
				cp->log_wait_us = cp->prod_wait_us;
				uint32_t occ_now = bps_ms ? cp->ring.len / bps_ms : 0;
				pthread_mutex_unlock(&cp->mu);
				uint32_t median_ms = 0;
				if (samples) {
					uint32_t acc = 0;
					for (int i = 0; i < 16; i++) { acc += hist[i]; if (acc * 2 >= samples) { median_ms = (uint32_t)i * 10 + 5; break; } }
				}
				fprintf(stderr, "    audio cubeb port %d stats: mode %d latency %u frames bank %u ms | short +%llu calls +%llu frames/5s (total %llu) | ring min %u median ~%u now %u ms | producer wait %.1f ms/5s\n",
					dev, audio_latency_mode(), cp->latency_frames, cp->bank_ms,
					(unsigned long long)d_short, (unsigned long long)d_frames,
					(unsigned long long)cp->cb_short_calls,
					occ_min == 0xFFFFFFFFu ? 0 : occ_min, median_ms, occ_now, d_wait / 1000.0);
				cp->log_us = now;
			}
		}
	}
	if (b) sched_block_end();
}
#endif
void audio_output(int dev, const void *buf, uint32_t bytes) {
	if (dev < 1 || dev > nstreams) return;
#ifdef RECOMP_CUBEB
	if (cubeb_ports[dev - 1]) { cubeb_output(dev, buf, bytes); return; }
#endif
	if (!streams[dev - 1]) return;
	SDL_AudioStream *s = streams[dev - 1];
	/* the overlay is open, or the menu bar's Game > Pause is on: the game is paused (display.c's vblank
	 * wait parks it; see that file's comment), but a buffer already queued before the pause would
	 * otherwise keep playing out -- drop this one and clear what's left so the pause is silent at
	 * once, not a fraction of a second late */
	if (overlay_game_paused()) {
		SDL_ClearAudioStream(s);
		/* and the game's audio thread waits the pause out with the rest of the game. Returned to at once, it ran its
		 * sound system flat out for as long as the menu stayed open -- every voice and stream played on to its end
		 * unheard (Killzone: three times real time over a session with menu visits; after them its streamed ambience
		 * and dialogue had run dry or out of step) */
		int b = sched_block_begin();
		while (overlay_game_paused()) SDL_Delay(5);
		if (b) sched_block_end();
		return;
	}
	/* metrics.c's audio stats: a port that already held less than one buffer's worth when this
	 * one arrives was about to run (or just ran) dry -- the best this path can tell about an
	 * underrun without deeper SDL hooks, counted cumulatively across the run */
	static uint32_t underruns;
	if (SDL_GetAudioStreamQueued(s) < (int)bytes) underruns++;
	/* the master volume (settings "volume" 0..1, the menu's slider; RECOMP_VOLUME wins): the port's
	 * gain, set when it changes */
	static float applied[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
	float vol = getenv("RECOMP_VOLUME") ? (float)atof(getenv("RECOMP_VOLUME")) : (float)settings_float("volume", 1.0);
	if (vol < 0) vol = 0; if (vol > 1) vol = 1;
	if (vol != applied[dev - 1]) { SDL_SetAudioStreamGain(s, vol); applied[dev - 1] = vol; }
	/* the audio delay: av_auto_delay's measured A/V sync (plus settings.ini's "audio_sync_trim_ms" fine-tune),
	 * that much audio held in the port's queue beyond the pacing depth, so everything the game hands over
	 * reaches the speakers that much later while the game's own timing (the buffers it has handed over)
	 * is unchanged. The queue is topped up with silence when it holds less (the delay rose, or the port
	 * ran dry); a lower delay drains through the pacing wait below. (A fixed delay, settings
	 * "audio_delay_ms" / RECOMP_AUDIO_DELAY_MS, was removed 2026-10-15: the dialogue running ahead of the
	 * lips it was set to hide was NGS reporting a stereo voice's samples at half the hardware's count --
	 * ngs.c h_voice_state -- and a fixed number went stale with every fix.) */
	int extra = 0;
	{	int frame = (int)achan[dev - 1] * 2, q = SDL_GetAudioStreamQueued(s);
		static int dev_frames = -1; if (dev_frames < 0) dev_frames = getenv("RECOMP_AUDIO_FRAMES") ? atoi(getenv("RECOMP_AUDIO_FRAMES")) : 256;
		{	/* this port's own latency for the new buffer, our delay excluded (av_auto_delay) */
			float bpms = (float)afreq[dev - 1] / 1000.0f * (float)frame, held = av_applied[dev - 1] > 0 ? (float)av_applied[dev - 1] * bpms : 0;
			float lat = ((float)q - held) / bpms; if (lat < 0) lat = 0;
			lat += (float)dev_frames * 1000.0f / (float)afreq[dev - 1];
			av_audio_ms[dev - 1] += (lat - av_audio_ms[dev - 1]) * 0.05f;
		}
		int dms = av_auto_delay(dev - 1);
		extra = (int)((uint64_t)dms * afreq[dev - 1] / 1000) * frame;
		/* Senran v7: pad silence only when the delay itself rises (or first applies), never
		 * merely because the queue drained below it. v6's log: delay 72 ms, queue ~60 ms at
		 * every 5.3 ms buffer while frames dropped, so nearly every buffer was preceded by a
		 * silence insert (2674 inserts, 28.5 s of silence) -- the audible stutter. When the
		 * game produces slower than realtime the queue is supposed to drain; topping it back
		 * up with silence manufactures gaps without restoring sync. Continuity first: the
		 * effective delay shrinks during a drop and the adaptive margin below lets the
		 * producer run ahead again when it gets CPU time. RECOMP_AUDIO_PAD_TOPUP=1 restores
		 * the old top-up. */
		static int pad_topup = -1; if (pad_topup < 0) { const char *e = getenv("RECOMP_AUDIO_PAD_TOPUP"); pad_topup = !(e && *e == '0'); }   /* Senran v8: v6 top-up is the default again (v7's pad-on-rise starved the queue: underruns 4 -> 817 on Nelliel's phone); RECOMP_AUDIO_PAD_TOPUP=0 opts back into the v7 experiment */
		int pad_want = 0;
		if (extra && q < extra) {
			pad_want = extra - q;
			if (!pad_topup && av_last_extra[dev - 1] >= 0) {
				int rise = extra - av_last_extra[dev - 1];
				pad_want = rise > 0 && rise < pad_want ? rise : rise > 0 ? pad_want : 0;
			}
		}
		av_last_extra[dev - 1] = extra;
		if (pad_want > 0) {
			static uint8_t zero[8192];
			int padded = pad_want / frame * frame;
			/* v101 (mode 2 only): pad = decaying replay of the previous tail, not a
			 * hard silence splice; the real buffer below fades in. Normal mode keeps
			 * the exact v6 silence top-up for A/B. */
			static int splice = -1; if (splice < 0) { const char *tm = getenv("RECOMP_THREAD_MODE"); splice = tm && *tm == '9'; /* v102: mode 2 retired, splice only via impossible env value */ }
			if (splice && padded > 0) {
				int pframes = padded / frame, ch = (int)achan[dev - 1];
				int16_t *padbuf = malloc((size_t)padded);
				if (padbuf) {
					audio_splice_pad(padbuf, pframes, ch, audio_tail[dev - 1], audio_tail_frames[dev - 1]);
					SDL_PutAudioStreamData(s, padbuf, padded); free(padbuf);
					audio_fade_next[dev - 1] = 1;
				} else for (int pad = padded; pad > 0;) { int n = pad < (int)sizeof zero ? pad : (int)sizeof zero; SDL_PutAudioStreamData(s, zero, n); pad -= n; }
			} else
			for (int pad = padded; pad > 0;) { int n = pad < (int)sizeof zero ? pad : (int)sizeof zero; SDL_PutAudioStreamData(s, zero, n); pad -= n; }
			/* RECOMP_AUDIO_PAD_LOG=1: how often silence goes in between a port's buffers, and how much (each one is an audible gap) */
			static int padlog = -1; if (padlog < 0) { const char *e = getenv("RECOMP_AUDIO_PAD_LOG"); const char *tm = getenv("RECOMP_THREAD_MODE"); padlog = (e && *e && *e != '0'); (void)tm; }   /* v100: mode audio-stabil logs silence inserts (aggregated) as crackle evidence */
			if (padlog && padded > 0) {
				static uint32_t pads[8]; static uint64_t pad_bytes[8], buffers[8]; static uint64_t last_us;
				pads[dev - 1]++; pad_bytes[dev - 1] += (uint64_t)padded;
				uint64_t t = SDL_GetTicksNS() / 1000;
				if (t - last_us > 5000000) {
					last_us = t;
					for (int i = 0; i < nstreams; i++) if (pads[i]) fprintf(stderr, "    audio pad: port %d %u silence inserts, %.1f ms total (delay %d ms, buffer %u bytes, queue %d before)\n",
						i + 1, pads[i], (double)pad_bytes[i] / ((double)achan[i] * 2 * afreq[i] / 1000.0), av_applied[i], bytes, q);
				}
				(void)buffers;
			}
		}
	}
	{	/* v101: fade in after a smoothed pad; remember this tail for the next pad */
		int ch = (int)achan[dev - 1], fr = ch ? (int)bytes / (ch * 2) : 0;
		if (audio_fade_next[dev - 1] && fr > 0 && ch <= 8) {
			int16_t *copy = malloc(bytes);
			if (copy) { memcpy(copy, buf, bytes); audio_splice_fade_in(copy, fr, ch); SDL_PutAudioStreamData(s, copy, (int)bytes); free(copy); }
			else SDL_PutAudioStreamData(s, buf, (int)bytes);
			audio_fade_next[dev - 1] = 0;
		} else SDL_PutAudioStreamData(s, buf, (int)bytes);
		if (fr > 0 && ch > 0 && ch <= 8) {
			int tf = fr < AUDIO_SPLICE_TAIL_FRAMES ? fr : AUDIO_SPLICE_TAIL_FRAMES;
			memcpy(audio_tail[dev - 1], (const int16_t *)buf + (size_t)(fr - tf) * ch, (size_t)tf * ch * 2);
			audio_tail_frames[dev - 1] = tf;
		}
	}
	{	uint32_t ms = 0;
		for (int i = 0; i < nstreams; i++) { if (!streams[i]) continue; int q = SDL_GetAudioStreamQueued(streams[i]);   /* (a released port's slot: no stream) */ uint32_t bps = achan[i] * 2 * (afreq[i] / 1000); if (bps) ms += (uint32_t)q / bps; }
		metrics_set_audio(ms, (uint32_t)nstreams, underruns);
	}
	/* pacing: the call returns once at most `depth` buffers wait behind the one playing -- the Vita's
	 * output is double-buffered (one pending), and a game times its cutscenes by the buffers it has
	 * handed over. Three (until 2026-10-09) put Uncharted's dialogue port (1024-sample buffers) up to
	 * ~85 ms behind the lips. settings "audio_buffers" 1..4 (default 1; RECOMP_AUDIO_QUEUE wins): more if
	 * a slow machine crackles. The pacing sleep gives the guest thread's run slot up (RECOMP_SCHED). */
	static int depth = -1;
	if (depth < 0) { depth = getenv("RECOMP_AUDIO_QUEUE") ? atoi(getenv("RECOMP_AUDIO_QUEUE")) : settings_int("audio_buffers", 1); if (depth < 1) depth = 1; if (depth > 4) depth = 4; }
	/* and at least one device buffer (its real size) plus one of these ahead: audio_pace.h */
	int margin = audio_pace_margin(depth, (int)bytes, adev_frames[dev - 1] * (int)achan[dev - 1] * 2);
	/* Senran v7 adaptive margin: while frames drop (measured flip period > 40 ms) the audio
	 * producer may run up to one frame period further ahead (capped 120 ms), so a burst of
	 * CPU time banks audio against the next slow frame instead of blocking at ~10 ms of
	 * margin. At a healthy frame rate the margin is exactly as before, so lip-sync there is
	 * unchanged; during a drop the picture is already late and continuity wins. The extra
	 * drains naturally once the period recovers. RECOMP_AUDIO_ADAPT=0 disables. */
	{	static int adapt = -1; if (adapt < 0) { const char *e = getenv("RECOMP_AUDIO_ADAPT"); const char *tm = getenv("RECOMP_THREAD_MODE"); adapt = (e && *e && *e != '0'); (void)tm; }   /* Senran v8: adaptive margin OFF by default (exact v6 pacing, pad top-up kept); v100 enables ONLY the banking margin in thread mode 2 (Normal+audio stabil), without v7's pad-on-rise change that starved the queue */
		if (adapt) {
			extern float display_frame_period_ms(void);
			float period = display_frame_period_ms();
			if (period > 40.0f) {
				float add_ms = period > 40.0f ? 40.0f : period;   /* v101: banking capped 40 ms (v100 60 ms + CRI on aq core flickered; placement is Normal now, cap stays conservative) */
				margin += (int)(add_ms * (float)afreq[dev - 1] / 1000.0f) * (int)achan[dev - 1] * 2;
			}
		}
	}
	if (SDL_GetAudioStreamQueued(s) > margin + extra) {
		/* CRI audit: sleep until the queue is about to cross the target
		 * (audio_pace_sleep_ms) instead of polling every 1 ms -- the Atom
		 * thread is nice -16 on the window core, so its ~1000 wakeups/s
		 * preempted window/CpuFunc; the target and return timing are
		 * unchanged, only wakeups drop. RECOMP_AUDIO_PACE_POLL=1: old poll. */
		static int pace_poll = -1; if (pace_poll < 0) { const char *e = getenv("RECOMP_AUDIO_PACE_POLL"); pace_poll = e && *e && *e != '0'; }
		int b = sched_block_begin();
		int q;
		while ((q = SDL_GetAudioStreamQueued(s)) > margin + extra)
			SDL_Delay(pace_poll ? 1 : (uint32_t)audio_pace_sleep_ms(q, margin + extra, (int)afreq[dev - 1] * (int)achan[dev - 1] * 2 / 1000));
		if (b) sched_block_end();
	}
}

/* the GPU backend's frame: blitted (on the game thread) into one of three RGBA8 textures here, the
 * present loop shows the latest; three so the one being written is never the one being shown */
static SDL_GPUTexture *gtex[3]; static uint32_t gtw[3], gth[3]; static int gidx = -1, gshow = -1, gnew;
static uint64_t gseq, gseq_shown, g_dropped, g_repeat;   /* v83 present/flicker evidence */
static uint64_t last_submit_us, stat_submits, stat_fast_submits, stat_min_interval_us;   /* v84 present pacing + mailbox-replace-risk evidence */
/* Senran v90 pacing evidence (1x Native 60 session: GPU busy ~78%, fast-submits 0, repeat 0, yet 361 guest
 * frames dropped/superseded in the 1x segment and flicker confirmed -- min-interval pacing is relative to
 * the last submit, not phase-locked to scanout, so submits land at arbitrary phase and frames hold 1 vs 2
 * refreshes irregularly). Per 5 s log interval: submit-interval histogram, risk submits closer than one
 * refresh period, dropped/repeat deltas, pacing waits/bypasses, and the shown frame's age at submit
 * (stale > period, just-in-time < 2 ms = mailbox-replace risk). RECOMP_PRESENT_MARGIN_US shifts the
 * pacing due time for A/B (default -1000 = v84 exactly). */
static uint64_t pace_hist[9];   /* submit interval ms: <4 4-8 8-12 12-16 16-20 20-25 25-33 33-50 50+ */
static uint64_t pace_risk, pace_waits, pace_wait_us, pace_wait_max_us, pace_bypass;
static uint64_t pace_age_n, pace_age_sum_us, pace_age_max_us, pace_age_stale, pace_age_jit;
static uint64_t pace_last_dropped, pace_last_repeat;
static AcqSplit acq_split;   /* vc215-fix2: what acquire_ms/present_ms really waited on, per pacing log window */
/* Senran v91 present grid (present_grid.h): due slots anchored at
 * anchor + k*period instead of last_submit + period + margin, so submit
 * jitter cannot drift the phase vs scanout (v90 1.5x: waits 6.49 ms avg
 * on ~62% of submits, dropped 574, screen flicker with GPU 76% and
 * aspect stable -- hold 1 vs 2 refreshes irregularly). The sleep holds
 * no gfx_lock (taken later, at acquire) and does not block guest
 * rendering; it only delays the window pick/submit, and the latest
 * frame is picked after the wait. RECOMP_PRESENT_GRID=0 = v90 due. */
static PresentGrid present_grid;
static uint64_t pace_last_resyncs;
static int present_grid_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_PRESENT_GRID"); v = !(e && *e == '0'); } return v; }
static int present_pacing_on(void) {   /* v84: settings present_pacing (default on), RECOMP_PRESENT_MIN_INTERVAL wins */
	const char *e = getenv("RECOMP_PRESENT_MIN_INTERVAL");
	if (e && *e) return *e != '0';
	return settings_int("present_pacing", 1) != 0;
}
static int64_t present_margin_us(void) {   /* v90: default -1000 (v84 period-1ms); clamp to a sane A/B range */
	static int64_t v = INT64_MIN;
	if (v == INT64_MIN) { const char *e = getenv("RECOMP_PRESENT_MARGIN_US"); v = e && *e ? atoll(e) : -1000;
		if (v < -8000) v = -8000; if (v > 4000) v = 4000; }
	return v;
}
static float panel_refresh_hz(void) {
#ifdef __ANDROID__
	/* SDL's Android mode is frozen at surface creation (SDLSurface reads
	 * Display.getRefreshRate() in surfaceChanged only), i.e. usually the
	 * pre-vote 60 Hz even after NativActivity's refresh vote switched a
	 * 120 Hz panel up for Native/framegen 90/120. Ask Java for the actual
	 * current mode instead, cached 500 ms (this runs per present via the
	 * pacing period; the JNI call itself is at most twice a second).
	 * Falls back to SDL's mode when Java has no answer. */
	{
		static float cached_hz; static uint64_t cached_at; static int java_dead;
		uint64_t now = now_us();
		if (!java_dead && (!cached_at || now - cached_at > 500000)) {
			cached_at = now;
			JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
			jobject act = env ? (jobject)SDL_GetAndroidActivity() : 0;
			if (env && act) {
				static jmethodID mid;
				if (!mid) {
					jclass cls = (*env)->GetObjectClass(env, act);
					if (cls) { mid = (*env)->GetMethodID(env, cls, "displayRefreshHz", "()F"); (*env)->DeleteLocalRef(env, cls); }
					if (!mid) java_dead = 1;
				}
				if (mid) {
					float hz = (*env)->CallFloatMethod(env, act, mid);
					if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); java_dead = 1; }
					else if (hz > 1) cached_hz = hz;
				}
				(*env)->DeleteLocalRef(env, act);
			}
		}
		if (cached_hz > 1) return cached_hz;
	}
#endif
	const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
	return dm && dm->refresh_rate > 1 ? dm->refresh_rate : 60.0f;
}
static uint32_t gtl[3]; static int gfused[3];   /* Senran v25: slot already FXAA'd at capture (post_fxaa_into) */   /* each one's mip levels (window_present_gpu: more than one when it is over twice the window's size) */
void window_pixel_size(uint32_t *w, uint32_t *h) { *w = win_pw; *h = win_ph; }
static uint64_t gready_us[3];   /* when each was handed over (the game's flip, as the GPU backend presents it): RECOMP_LATENCY_LOG */
/* Frame generation (settings "framegen" = multiplier x100, default 0;
 * RECOMP_FRAMEGEN wins when set; frame_rates.h fg_*): 150 = 1.5x (30->45),
 * 200 = 2x (30->60, 45->90, 60->120); legacy 1 migrates to 200 at base 30
 * only. The present loop blends prev+curr (post.c's post_present_blend, at
 * frame resolution, FXAA/CAS once on the blend) on a new GPU frame whose
 * flip-to-flip interval passes fg_gate for the effective base rate:
 *  - 2x: blend alpha 0.5 presented at once, curr itself owed one output
 *    period later (16.7/11.1/8.3 ms), +one output period of latency.
 *  - 1.5x (30->45, 3 outputs per 2 base frames, even 22.2 ms slots):
 *    phase 0 frame A is held -- blend(prev,A,2/3) due 11.1 ms after A's
 *    flip, nothing presented at A's arrival; phase 1 frame B presents
 *    blend(A,B,1/3) at once and owes orig B 22.2 ms after B's flip.
 *    Latency ~22 ms; some base frames show only inside blends (3:2).
 * Anything else -- interval outside the gate (loading, scene cut, rate
 * switch), a size/aspect/movie-tag change, overlay/dialog open, the CPU
 * path, movie fallback (suspended, ratio would flap) -- presents plainly
 * and resyncs prev/phase, so a blend never spans a discontinuity. The
 * pending blend's prev+curr slots are pinned against the producer.
 * Submitted output above the panel refresh (90/120 on a 60 Hz panel) is
 * still submitted (mailbox keeps the newest); the log/HUD disclose
 * submitted vs panel cap -- the display cannot show more than its refresh.
 * Off (the default) fg_pending_idx stays -1 and the loop is the old loop. */
static int fg_prev_idx = -1;              /* the last shown GPU frame's gtex slot (the blend's prev); -1: none usable */
static uint64_t fg_prev_ready_us;         /* its gready_us: the base interval is measured flip-to-flip, not present-to-present */
static int fg_pending_idx = -1;           /* curr owed a present at fg_pending_due_us (orig, or the 1.5x held blend's curr) */
static int fg_pending_kind;               /* 0 none, 1 original, 2 held blend (1.5x phase 0) */
static int fg_pending_prev_idx = -1;      /* held blend's prev slot (pinned with fg_pending_idx) */
static float fg_pending_alpha = 0.5f;
static uint64_t fg_pending_due_us;
static int fg_phase;                      /* 1.5x: next accepted base frame is phase 0 (hold) or 1 (immediate) */
static int fg_pin0 = -1, fg_pin1 = -1;    /* gtex slots the producer must not overwrite (held blend) */
static uint64_t fg_dropped_pending;       /* held blends superseded by a newer base frame before their due time */
static volatile float fg_base_fps_v, fg_out_fps_v, fg_blend_ms_v;   /* EMAs for the HUD (getters below) */
static uint64_t fg_last_base_ready_us, fg_last_out_us, fg_last_log_us, fg_last_blend_us; static unsigned fg_blends_since_log;
static int fg_blocked_logged;
static int fg_env(void) {   /* -1 unset, else RECOMP_FRAMEGEN's raw value (cached: env doesn't change under us) */
	static int v = -2;
	if (v == -2) { const char *e = getenv("RECOMP_FRAMEGEN"); v = e && *e ? atoi(e) : -1; }
	return v;
}
int display_frame_rate(void);            /* display.c: effective 30 | 45 | 60 | 90 | 120 */
int display_native_requested_rate(void); /* display.c: requested rate, even in movie fallback */
int display_native_fallback(void);       /* display.c: 1 = movie fallback holds 30 */
int window_framegen_mult(void) {   /* 0 | 150 | 200 as requested (legacy 1 judged against the requested base) */
	int e = fg_env();
	return fg_mult(e >= 0 ? e : settings_int("framegen", 0), display_native_requested_rate());
}
int window_framegen_requested(void) { return window_framegen_mult() != 0; }
int window_framegen_base(void) { return display_frame_rate(); }   /* effective base the scheduler gates on */
int window_framegen_target(void) { return fg_target(display_frame_rate(), window_framegen_mult()); }
int window_framegen_on(void) {   /* v90: valid pair for the effective base and not movie-suspended;
	 * an invalid stored combo (45+150, 60+150, legacy 1 at 45/60) is simply inactive, never a crash */
	return fg_valid(display_frame_rate(), window_framegen_mult()) && !display_native_fallback();
}
int window_framegen_blocked(void) {   /* on, but auto-disabled at render scale >= 2x only when
	 * RECOMP_FRAMEGEN_BLOCK_2X=1 (v73: framegen may run at 2x; the gate falls back by itself) */
	static int block2x = -1;
	if (block2x < 0) { const char *e = getenv("RECOMP_FRAMEGEN_BLOCK_2X"); block2x = e && *e && *e != '0'; }
	if (!block2x) return 0;
	extern int gfx_gpu_render_scale(void);
	return window_framegen_on() && fg_env() < 0 && gfx_gpu_render_scale() >= 8;   /* quarter units: >= 2x */
}
int window_framegen_active(void) { return window_framegen_on() && !window_framegen_blocked(); }   /* effective: blends can happen */
float window_framegen_base_fps(void) { return fg_base_fps_v; }       /* the game's own frame rate (EMA of flip intervals) */
float window_framegen_output_fps(void) { return fg_out_fps_v; }      /* submitted presents a second while active (EMA; panel may cap display) */
float window_framegen_ms(void) { return fg_blend_ms_v; }             /* the blend present's CPU record time, ms (EMA; not GPU time) */
void window_framegen_stats(float *base_fps, float *output_fps, float *blend_ms, int *effective) {
	if (base_fps) *base_fps = fg_base_fps_v;
	if (output_fps) *output_fps = fg_out_fps_v;
	if (blend_ms) *blend_ms = fg_blend_ms_v;
	if (effective) *effective = window_framegen_active();
}
void window_framegen_info(int *base, int *mult, int *target, float *panel_hz) {   /* overlay/metrics: matrix + panel cap disclosure */
	if (base) *base = display_frame_rate();
	if (mult) *mult = window_framegen_mult();
	if (target) *target = window_framegen_active() ? window_framegen_target() : 0;
	if (panel_hz) *panel_hz = panel_refresh_hz();
}
void window_pacing_info(unsigned long long *dropped, unsigned long long *repeat, unsigned long long *fast,
                        float *age_ms, float *panel_hz) {   /* metrics perf CSV: cumulative + mean frame age */
	if (dropped) *dropped = g_dropped;
	if (repeat) *repeat = g_repeat;
	if (fast) *fast = stat_fast_submits;
	if (age_ms) *age_ms = pace_age_n ? (float)((double)pace_age_sum_us / (double)pace_age_n / 1000.0) : -1.0f;
	if (panel_hz) *panel_hz = panel_refresh_hz();
}
static void fg_note_base(uint64_t ready) {   /* base fps EMA from flip-to-flip intervals */
	if (fg_last_base_ready_us && ready > fg_last_base_ready_us) {
		uint64_t interval = ready - fg_last_base_ready_us;
		if (interval >= 5000 && interval <= 200000) {
			float fps = 1000000.0f / (float)interval;
			fg_base_fps_v = fg_base_fps_v > 0 ? fg_base_fps_v + (fps - fg_base_fps_v) * 0.1f : fps;
		}
	}
	fg_last_base_ready_us = ready;
}
static void fg_clear_pending(void) { fg_pending_idx = -1; fg_pending_kind = 0; fg_pending_prev_idx = -1; fg_pin0 = fg_pin1 = -1; }
static int frames_in_flight = 2;
/* the overlay needs real pixels to blend against, and the GPU-rendered path's frame never otherwise
 * touches the CPU; these two transfer buffers (one each direction -- SDL_GPU's usage hint may pick
 * different memory for them, so one buffer doesn't stand in for both) round-trip it through the
 * composite only while the overlay is actually on. ensure_osd_rt resizes both together. */
static SDL_GPUTransferBuffer *osd_dl, *osd_ul; static uint32_t osd_rtw, osd_rth;
static int ensure_osd_rt(uint32_t w, uint32_t h) {
	if (osd_dl && osd_rtw == w && osd_rth == h) return 1;
	if (osd_dl) SDL_ReleaseGPUTransferBuffer(gpu, osd_dl);
	if (osd_ul) SDL_ReleaseGPUTransferBuffer(gpu, osd_ul);
	SDL_GPUTransferBufferCreateInfo dci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = 4 * w * h };
	SDL_GPUTransferBufferCreateInfo uci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 4 * w * h };
	osd_dl = SDL_CreateGPUTransferBuffer(gpu, &dci); osd_ul = SDL_CreateGPUTransferBuffer(gpu, &uci);
	osd_rtw = w; osd_rth = h;
	return osd_dl && osd_ul;
}
/* the overlay onto a GPU-rendered frame: download `src`, composite on the CPU, upload into `dst`
 * (1 done, 0 if any step failed: the caller blits the plain frame instead) */
static int osd_round_trip(SDL_GPUTexture *src, SDL_GPUTexture *dst, uint32_t w, uint32_t h) {
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
	if (!cmd) return 0;
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTextureRegion sr = { .texture = src, .w = w, .h = h, .d = 1 };
	SDL_GPUTextureTransferInfo dt = { .transfer_buffer = osd_dl, .pixels_per_row = w, .rows_per_layer = h };
	SDL_DownloadFromGPUTexture(cp, &sr, &dt);
	SDL_EndGPUCopyPass(cp);
	SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
	if (fence) { SDL_WaitForGPUFences(gpu, true, &fence, 1); SDL_ReleaseGPUFence(gpu, fence); }
	void *dl = SDL_MapGPUTransferBuffer(gpu, osd_dl, false);
	void *ul = dl ? SDL_MapGPUTransferBuffer(gpu, osd_ul, true) : 0;
	if (ul) { memcpy(ul, dl, 4u * w * h); metrics_osd_composite((uint8_t *)ul, w, w, h); SDL_UnmapGPUTransferBuffer(gpu, osd_ul); }
	if (dl) SDL_UnmapGPUTransferBuffer(gpu, osd_dl);
	SDL_GPUCommandBuffer *cmd2 = ul ? SDL_AcquireGPUCommandBuffer(gpu) : 0;
	if (!cmd2) return 0;
	SDL_GPUCopyPass *up = SDL_BeginGPUCopyPass(cmd2);
	SDL_GPUTextureTransferInfo si = { .transfer_buffer = osd_ul, .pixels_per_row = w, .rows_per_layer = h };
	SDL_GPUTextureRegion dr = { .texture = dst, .w = w, .h = h, .d = 1 };
	SDL_UploadToGPUTexture(up, &si, &dr, true);
	SDL_EndGPUCopyPass(up);
	SDL_SubmitGPUCommandBuffer(cmd2);
	return 1;
}
static int osd_cpu(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_OSD_CPU") != 0; return v; }   /* RECOMP_OSD_CPU=1: the overlay composited into the frame's pixels on the CPU, as before the ImGui HUD */
void window_present_gpu(void *src, uint32_t w, uint32_t h, uint32_t src_w, int raw) {
	if (!active || !gpu || !w || !h || w > 16384 || h > 16384) return;
	pthread_mutex_lock(&lock);
	int n = (gidx + 1) % 3;
	/* v90 framegen 1.5x: the held blend's prev+curr slots are pinned; with
	 * 3 slots one is always free unless gshow is the third -- then the held
	 * blend is dropped (counted) rather than overwriting a pinned frame */
	for (int tries = 0; tries < 3 && (n == gshow || n == fg_pin0 || n == fg_pin1); tries++) n = (n + 1) % 3;
	if (n == gshow || n == fg_pin0 || n == fg_pin1) { fg_dropped_pending++; fg_clear_pending(); n = (gidx + 1) % 3; if (n == gshow) n = (n + 1) % 3; }
	slot_k[n] = window_aspect_present_k(); slot_movie[n] = aspect_movie_native;   /* v80: tag this frame slot */
	/* a frame over twice the window's size (render scale 4x and up on most displays) carries mip levels,
	 * so the present loop can blit from the level just above the window's size: a linear blit across a
	 * bigger ratio samples only some of the pixels -- the extra resolution came out as shimmer instead of
	 * supersampling */
	uint32_t levels = 1;
	if (win_pw && win_ph) while (levels < 6 && (w >> levels) >= win_pw && (h >> levels) >= win_ph) levels++;
	if (gtex[n] && (gtw[n] != w || gth[n] != h || gtl[n] != levels)) { SDL_ReleaseGPUTexture(gpu, gtex[n]); gtex[n] = 0; }
	if (!gtex[n]) {
		SDL_GPUTextureCreateInfo ci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
			.width = w, .height = h, .layer_count_or_depth = 1, .num_levels = levels, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		gtex[n] = SDL_CreateGPUTexture(gpu, &ci); gtw[n] = w; gth[n] = h; gtl[n] = levels;
		if (!gtex[n]) {   /* frame-sized slot (5760x3264+mips at 6x): hold the previous frame, step the render scale down next scene instead of retrying this allocation every present */
			extern void gfx_gpu_render_scale_alloc_failed(const char *, uint32_t, uint32_t);
			gfx_gpu_render_scale_alloc_failed("present slot", w, h);
		}
	}
	/* the overlay is off here by default (RECOMP_OSD=0, metrics.c's own comment says why): without
	 * a blending shader of its own in gfx_gpu.c (not written yet), the only way to blend a
	 * translucent overlay onto a frame that's already a GPU texture is to round-trip it through the
	 * CPU -- download `src`, composite, re-upload into gtex[n] below -- with a GPU fence wait to
	 * make the download safe to read. That's a real per-frame stall, only worth paying when someone
	 * actually asked to see the overlay (F1 or RECOMP_OSD=1|2); otherwise this falls through to the
	 * plain same-GPU blit at the bottom, unchanged from before this feature existed. */
	/* ... which is why, with the ImGui overlay up (overlay_draws_hud: every windowed run), the lines are
	 * now drawn by ImGui into the swapchain in the present loop below, beside the touch markers
	 * (overlay_marks), and this round trip isn't taken: the overlay on, the frame no longer costs a GPU
	 * sync. Our test setup had osd=2 on at render scale 2: 8 MB down, 8 MB up and the frame's whole
	 * GPU time waited for, every frame. RECOMP_OSD_CPU=1: the composite below, as before. */
	int osd = gtex[n] && metrics_osd_level() > 0 && !(overlay_draws_hud() && !osd_cpu()) && ensure_osd_rt(w, h);
	if (osd) {
		/* the round trip waits on the GPU: not under the lock the present loop takes every
		 * iteration. Only this thread (gfx_gpu_present, under the renderer's lock) uses the
		 * transfer buffers, and slot n can't be shown until it's published below. */
		SDL_GPUTexture *dst = gtex[n];
		pthread_mutex_unlock(&lock);
		int done = osd_round_trip(src, dst, w, h);
		pthread_mutex_lock(&lock);
		if (done) { gidx = n; gnew = 1; gseq++; new_frame = 0; gfused[n] = 0; gready_us[n] = now_us(); } else osd = 0;
	}
	if (!osd) {
		SDL_GPUCommandBuffer *cmd = gtex[n] ? SDL_AcquireGPUCommandBuffer(gpu) : 0;
		/* Senran v25: fuse the present copy with FXAA (scene -> gtex through FXAA instead of a
		 * plain blit, present then skips FXAA into aa_tex). Not raw sRGB, not framegen (its
		 * blend must see un-FXAA'd prev/curr), not the OSD round trip above. */
		extern int post_fxaa_wanted(void);
		extern int post_fxaa_into(SDL_GPUDevice *, SDL_GPUCommandBuffer *, SDL_GPUTexture *, SDL_GPUTexture *, uint32_t, uint32_t, uint32_t, int);
		int fuse_aa = cmd && !raw && !window_framegen_active() ? post_fxaa_wanted() : 0;
		gfused[n] = fuse_aa && post_fxaa_into(gpu, cmd, src, gtex[n], w, h, src_w, fuse_aa);
		if (gfused[n]) {
		} else if (cmd && raw) {
			/* raw: an sRGB frame (Killzone's). A blit would decode it on the way into this plain texture; a copy moves
			 * the bytes as they are, which is what the display scans out */
			SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
			SDL_GPUTextureLocation s = { .texture = src }, d = { .texture = gtex[n] };
			SDL_CopyGPUTextureToTexture(cp, &s, &d, w, h, 1, false);
			SDL_EndGPUCopyPass(cp);
		} else if (cmd) {
			SDL_GPUBlitInfo blit = { .source = { .texture = src, .w = w, .h = h }, .destination = { .texture = gtex[n], .w = w, .h = h }, .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_NEAREST, .cycle = true };   /* v17 choice 4 */
			SDL_BlitGPUTexture(cmd, &blit);
		}
		if (cmd) {
			if (gtl[n] > 1) SDL_GenerateMipmapsForGPUTexture(cmd, gtex[n]);
			SDL_SubmitGPUCommandBuffer(cmd);
			gidx = n; gnew = 1; gseq++; new_frame = 0; gready_us[n] = now_us();
		}
	}
	pthread_mutex_unlock(&lock);
}
/* RECOMP_OVERLAY_DUMP=path.ppm (a verification aid, no window needed): the first time this frame
 * passes through here, render the in-game menu once, forced open, over a copy of it, and write the
 * result -- then let the run carry on exactly as before. It calls overlay_render_forced, never
 * overlay_open/overlay_is_open, so nothing else that keys off the overlay being open (display.c's
 * pause gate, this file's own input routing and audio mute above) is ever affected by it; a run with
 * this unset pays one cached getenv and a branch, same as metrics.c's RECOMP_OSD_DUMP. Works with
 * either graphics backend: by the time window_present is called, RECOMP_GFX=gpu has already synced
 * its rendered frame into this same guest memory (gfx_gpu.c's present, for exactly this reason). */
/* RECOMP_OVERLAY_DUMP_PAD=ps|xbox|switch (a test's, with RECOMP_OVERLAY_DUMP): a virtual controller of that kind (SDL's
 * virtual joystick, a real pad's vendor and product ids, so SDL names its type as for the real one) attached before the dump,
 * so the menu's foot shows that pad's button names (UI-01e) without a controller plugged in; with SteamDeck=1, the Deck's */
static void dump_virtual_pad(void) {
	const char *k = getenv("RECOMP_OVERLAY_DUMP_PAD");
	if (!k || !*k) return;
	const int ps = !strcmp(k, "ps"), sw = !strcmp(k, "switch");
	if (!SDL_WasInit(SDL_INIT_GAMEPAD) && !SDL_InitSubSystem(SDL_INIT_GAMEPAD)) { fprintf(stderr, "RECOMP_OVERLAY_DUMP_PAD: %s\n", SDL_GetError()); return; }
	SDL_VirtualJoystickDesc d; SDL_INIT_INTERFACE(&d);
	d.type = SDL_JOYSTICK_TYPE_GAMEPAD; d.naxes = SDL_GAMEPAD_AXIS_COUNT; d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
	d.vendor_id = ps ? 0x054c : sw ? 0x057e : 0x045e; d.product_id = ps ? 0x09cc : sw ? 0x2009 : 0x02ea;   /* DualShock 4, Switch Pro, Xbox One S */
	d.name = ps ? "virtual DualShock 4" : sw ? "virtual Switch Pro" : "virtual Xbox pad";
	const SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
	SDL_UpdateJoysticks();
	fprintf(stderr, "RECOMP_OVERLAY_DUMP_PAD: %s attached (id %u, gamepad type %d)\n", d.name, (unsigned)id, id ? (int)SDL_GetGamepadTypeForID(id) : -1);
}
static void overlay_dump_maybe(uint32_t base, uint32_t w, uint32_t h, uint32_t pitch) {
	static int done = -1;
	if (done < 0) { const char *e = getenv("RECOMP_OVERLAY_DUMP"); done = e ? 0 : 1; }
	if (done) return;
	/* vitarecomp test sets RECOMP_SHOT_LAST to the frame it's capturing (TEST_FRAMES) and exits the
	 * process right after writing that shot -- one window_present call later than this one, which as
	 * a result never happens (gfx_soft.c's gfx_soft_present calls shot() then checks that exit
	 * before it ever reaches window_present). Wait for the LAST window_present call the run will
	 * ever make instead: display_frames() reaches RECOMP_SHOT_LAST exactly once, on the call right
	 * before that exit -- as close to the shot frame as this hook can structurally get, and the same
	 * scene. Standalone (no RECOMP_SHOT_LAST), fire on the first frame there is. */
	extern uint64_t display_frames(void);
	static long target = -2; if (target == -2) { const char *e = getenv("RECOMP_SHOT_LAST"); target = e ? atol(e) : -1; }
	if (target >= 0 && (long)display_frames() != target) return;
	done = 1;
	const char *path = getenv("RECOMP_OVERLAY_DUMP");
	if (!gpu) { fprintf(stderr, "RECOMP_OVERLAY_DUMP: no GPU device, skipping\n"); return; }
	if (!overlay_init(gpu, 0, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM)) { fprintf(stderr, "RECOMP_OVERLAY_DUMP: overlay_init failed\n"); return; }
	dump_virtual_pad();
	uint8_t *tmp = malloc(4u * w * h);
	if (!tmp) return;
	for (uint32_t y = 0; y < h; y++) memcpy(tmp + 4u * w * y, G(base + 4 * pitch * y), 4u * w);
	/* RECOMP_OVERLAY_DUMP_SIZE=WxH: the menu as it looks in a window of that size -- the frame fitted into W x H
	 * first (dump_fit.h: aspect kept, centred, black bars), then everything below runs at W x H */
	{	uint32_t W, H; const char *sz = getenv("RECOMP_OVERLAY_DUMP_SIZE");
		if (sz && !dump_size_parse(sz, &W, &H)) fprintf(stderr, "RECOMP_OVERLAY_DUMP_SIZE: \"%s\" is not WxH (%d..%d each), using %ux%u\n", sz, DUMP_SIZE_MIN, DUMP_SIZE_MAX, w, h);
		else if (sz && (W != w || H != h)) {
			uint8_t *fit = malloc(4u * W * H);
			if (!fit) { fprintf(stderr, "RECOMP_OVERLAY_DUMP_SIZE: out of memory for %ux%u\n", W, H); free(tmp); return; }
			dump_fit(tmp, w, h, fit, W, H);
			free(tmp); tmp = fit; w = W; h = H;
		}
	}
	SDL_GPUTextureCreateInfo ci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
		.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
		.width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
	SDL_GPUTexture *tex = SDL_CreateGPUTexture(gpu, &ci);
	SDL_GPUTransferBufferCreateInfo uci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 4u * w * h };
	SDL_GPUTransferBuffer *up = SDL_CreateGPUTransferBuffer(gpu, &uci);
	SDL_GPUTransferBufferCreateInfo dci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = 4u * w * h };
	SDL_GPUTransferBuffer *down = SDL_CreateGPUTransferBuffer(gpu, &dci);
	if (!tex || !up || !down) {
		fprintf(stderr, "RECOMP_OVERLAY_DUMP: out of GPU memory\n"); free(tmp);
		if (tex) SDL_ReleaseGPUTexture(gpu, tex);
		if (up) SDL_ReleaseGPUTransferBuffer(gpu, up);
		if (down) SDL_ReleaseGPUTransferBuffer(gpu, down);
		return;
	}
	/* RECOMP_OVERLAY_DUMP_UI: what to show (overlay.h's overlay_render_forced; default the full menu), one
	 * dump per comma-separated entry, each over a fresh copy of the same frame, named f_<entry>.ppm when
	 * there are several */
	char uis[256]; snprintf(uis, sizeof uis, "%s", getenv("RECOMP_OVERLAY_DUMP_UI") ? getenv("RECOMP_OVERLAY_DUMP_UI") : "menu");
	int several = strchr(uis, ',') != 0;
	for (char *ui = strtok(uis, ","); ui; ui = strtok(0, ",")) {
		void *dst = SDL_MapGPUTransferBuffer(gpu, up, true);
		if (dst) { memcpy(dst, tmp, 4u * w * h); SDL_UnmapGPUTransferBuffer(gpu, up); }
		/* three command buffers in order: the frame's upload; the overlay's own (overlay_render_forced
		 * submits one per frame it draws -- the ImGui backend's buffers are per frame; the closed-state
		 * modes draw the HUD, RECOMP_OSD's lines, under the bar in that same frame, as the live path does);
		 * the download. The device runs them in submission order. */
		SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
		SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
		SDL_GPUTextureTransferInfo si = { .transfer_buffer = up, .pixels_per_row = w, .rows_per_layer = h };
		SDL_GPUTextureRegion dr = { .texture = tex, .w = w, .h = h, .d = 1 };
		SDL_UploadToGPUTexture(cp, &si, &dr, true);
		SDL_EndGPUCopyPass(cp);
		SDL_SubmitGPUCommandBuffer(cmd);
		overlay_render_forced(gpu, tex, w, h, ui);   /* draws over the uploaded frame: LOAD, not CLEAR */
		cmd = SDL_AcquireGPUCommandBuffer(gpu);
		SDL_GPUCopyPass *cp2 = SDL_BeginGPUCopyPass(cmd);
		SDL_GPUTextureRegion sr = { .texture = tex, .w = w, .h = h, .d = 1 };
		SDL_GPUTextureTransferInfo dt = { .transfer_buffer = down, .pixels_per_row = w, .rows_per_layer = h };
		SDL_DownloadFromGPUTexture(cp2, &sr, &dt);
		SDL_EndGPUCopyPass(cp2);
		SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
		if (fence) { SDL_WaitForGPUFences(gpu, true, &fence, 1); SDL_ReleaseGPUFence(gpu, fence); }
		char out[600]; const char *dot = strrchr(path, '.');
		/* the entry in the file name with ':' as '-' ("menu:Display" -> f_menu-Display.ppm): Windows refuses ':' in a name */
		char tag[64]; snprintf(tag, sizeof tag, "%s", ui); for (char *q = tag; *q; q++) if (*q == ':') *q = '-';
		if (several) snprintf(out, sizeof out, "%.*s_%s%s", (int)(dot ? dot - path : (long)strlen(path)), path, tag, dot ? dot : "");
		else snprintf(out, sizeof out, "%s", path);
		const uint8_t *px = SDL_MapGPUTransferBuffer(gpu, down, false);
		FILE *f = px ? fopen(out, "wb") : 0;
		if (f) {
			fprintf(f, "P6\n%u %u\n255\n", w, h);
			for (uint32_t i = 0; i < w * h; i++) fwrite(px + 4 * i, 1, 3, f);
			fclose(f);
			fprintf(stderr, "    overlay: wrote the %ux%u dump (%s) to %s\n", w, h, ui, out);
		} else fprintf(stderr, "RECOMP_OVERLAY_DUMP: cannot write %s (%s)\n", out, SDL_GetError());
		if (px) SDL_UnmapGPUTransferBuffer(gpu, down);
	}
	free(tmp);
	SDL_ReleaseGPUTransferBuffer(gpu, down); SDL_ReleaseGPUTransferBuffer(gpu, up); SDL_ReleaseGPUTexture(gpu, tex);
}
void window_present(uint32_t base, uint32_t w, uint32_t h, uint32_t pitch) {
	if (!w || !h || w > 4096 || h > 4096) return;
	overlay_dump_maybe(base, w, h, pitch);
	if (!active) return;
	pthread_mutex_lock(&lock);
	gnew = 0; gshow = -1; shown_slot = -2; cpu_k = window_aspect_present_k(); cpu_movie = aspect_movie_native;   /* a software frame supersedes any GPU one (v80: tagged) */
	if (!frame || fw != w || fh != h) { free(frame); frame = malloc(4 * w * h); fw = w; fh = h; }
	for (uint32_t y = 0; y < h; y++) memcpy(frame + 4 * w * y, G(base + 4 * pitch * y), 4 * w);
	new_frame = 1;
	pthread_mutex_unlock(&lock);
}

void window_input(uint32_t *b, uint8_t s[4]) {
	*b = buttons & ~(L3 | R3 | PAD_L2 | PAD_R2);
	for (int i = 0; i < 4; i++) s[i] = sticks[i];
	/* the sticks are the touch cursor while a bumper is held -- unless the touchpad is doing the touching
	 * (RB held only to put its fingers on the rear panel: the sticks stay the game's) */
	if (cur_mode && !touchpad_active()) s[0] = s[1] = s[2] = s[3] = 128;
	if (gesture_wanted()) s[2] = s[3] = 128;   /* a gesture window: the right stick flicks a swipe (window_touch_gesture_hint) */
	if (twist_wanted() && !kbm_on) s[0] = s[1] = s[2] = s[3] = 128;   /* a twist: the sticks are its fingers (window_touch_twist_hint) */
	if (tilt_section && (kbm_on || !pad_gyro)) s[0] = 128;   /* a tilt section: left/right is the tilt (A / D, a gyro-less pad's stick), not a step or a steer */
	*b |= osb_buttons;   /* (UI-01n) the on-screen buttons: pressed with whatever else is */
	{ unsigned lat = __atomic_exchange_n(&press_latch, 0, __ATOMIC_RELAXED);   /* v39 latch: deliver once, drop if stale (menu/loading) */
	  if (lat && now_us() - __atomic_load_n(&press_latch_us, __ATOMIC_RELAXED) < 200000) *b |= lat; }
	for (int k = 0; k < 2; k++) if (osb_stick_on[k]) { s[2 * k] = osb_sv[2 * k]; s[2 * k + 1] = osb_sv[2 * k + 1]; }
	if (cam_active && now_us() - cam_us < 100000) { s[2] = cam_sv[0]; s[3] = cam_sv[1]; }   /* v39/v41/v108 camera swipe -> right stick (every touch mode) */
}
/* a PS TV's pad (display.c: the "2" reads of port 1): the handheld's L and R are its L1 and R1, as a PS TV gives them to a
 * game that never asks; the other shoulder pair is its L2 and R2, and the stick clicks are there */
void window_input_pad2(uint32_t *b, uint8_t s[4]) {
	const uint32_t v = buttons;
	window_input(b, s);
	*b = (*b & ~(LTRIG | RTRIG)) | (v & LTRIG ? L1 : 0) | (v & RTRIG ? R1 : 0) | (v & PAD_L2 ? LTRIG : 0) | (v & PAD_R2 ? RTRIG : 0) | (v & (L3 | R3));
}

/* The two shoulder pairs, whichever physical pair each is ("shoulder_buttons": the triggers by default are pad_main).
 * pad_main: the game's L and R; with the touch cursor up (the other pair held) a press is the cursor's touch, like
 * Cross (two cursors: both go down), and a press that touched sends no L/R until it is let go, whatever the other pair
 * does meanwhile. pad_second: held, the touch cursor (left: the front panel, right: the rear; right wins when both are
 * held); a game playing a PS TV has no touch, and there it is the pad's L2 and R2. k: 0 left, 1 right. */
/* a physical button held now: an SDL button, or a trigger past its press point (PAD_TRIGGER_*: ptrig, the event loop's) */
static int pad_phys_down(SDL_Gamepad *pad, int b) {
	if (b == PAD_TRIGGER_LEFT || b == PAD_TRIGGER_RIGHT) return ptrig[b == PAD_TRIGGER_RIGHT];
	return pad && b >= 0 && b < SDL_GAMEPAD_BUTTON_COUNT && SDL_GetGamepadButton(pad, (SDL_GamepadButton)b);
}
static void pad_main(SDL_Gamepad *pad, int k, int dn) {
	(void)pad;
	int *on = k ? &rtrig_on : &ltrig_on; const uint32_t bit = k ? RTRIG : LTRIG;
	if (dn && !*on) { *on = 1; if (cur_mode) { cur_trig[k] = trig_touch[k] = 1; } else buttons |= bit; }
	else if (!dn && *on) { *on = 0; buttons &= ~bit; cur_trig[k] = trig_touch[k] = 0; }
	cur_down = cur_mode && (cur_cross || cur_trig[0] || cur_trig[1]);
}
static void pad_second(SDL_Gamepad *pad, int k, int dn) {
	if (display_pstv_active()) { const uint32_t bit = k ? PAD_R2 : PAD_L2; if (dn) buttons |= bit; else buttons &= ~bit; return; }
	if (k) rb_held = dn; else lb_held = dn;
	int m = rb_held ? 2 : lb_held ? 1 : 0;
	if (m != cur_mode) { cur_cross = cur_trig[0] = cur_trig[1] = 0; cur2_on = 0; cur_used_l = cur_used_r = 0; }   /* a cursor touch (and the split) ends with its mode */
	if (m && !cur_mode && pad && pad_phys_down(pad, pad_map[PADB_CROSS])) { cur_cross = 1; buttons &= ~CROSS; }   /* Cross already held (on whatever button it is bound -- U11): it's the touch now, not Cross */
	if (m && !cur_mode) for (int j = 0; j < 2; j++) if (j ? rtrig_on : ltrig_on) { cur_trig[j] = trig_touch[j] = 1; buttons &= ~(j ? RTRIG : LTRIG); }   /* L or R already held: the touch too */
	cur_mode = m;
	cur_down = m && (cur_cross || cur_trig[0] || cur_trig[1]);
}
/* (PAD-MAP) a physical press or release -- a button, a bumper, a trigger past its point (PAD_TRIGGER_*) -- as the row it is
 * bound to: L / R the game's (pad_main), L2 / R2 a PS TV's or the touch cursor (pad_second), Cross the cursor's touch while
 * that is up, the rest their Vita bits. The PS button's row is the menu's: the event loop opens it before the game sees it. */
static void pad_press(SDL_Gamepad *pad, int b, int dn) {
	const int i = pad_bind_find(pad_map, b);
	if (i < 0 || i == PADB_PS) return;
	if (i == PADB_L || i == PADB_R) { pad_main(pad, i == PADB_R, dn); return; }
	if (i == PADB_L2 || i == PADB_R2) { pad_second(pad, i == PADB_R2, dn); return; }
	if (i == PADB_CROSS && (cur_mode || cur_down || cur_cross)) {
		cur_cross = dn && cur_mode;            /* Cross is the touch while the cursor is up */
		cur_down = cur_mode && (cur_cross || cur_trig[0] || cur_trig[1]);
		if (!dn) buttons &= ~CROSS;            /* (a Cross pressed before the cursor, let go after) */
		return;
	}
	if (dn) { buttons |= pad_binds[i].bit; press_latch_add(pad_binds[i].bit); } else buttons &= ~pad_binds[i].bit;
}
/* display.c's layout card is offered only with a controller there: SDL's own list too, before the loop has seen its event */
static int pad_connected;   /* (the window loop's gamepad, for other threads) */
static void pad_close(SDL_Gamepad **pp) {   /* the player's controller let go: nothing it held stays held */
	if (!*pp) return;
	SDL_CloseGamepad(*pp); *pp = 0;
	__atomic_store_n(&pad_connected, 0, __ATOMIC_RELAXED); pad_gyro = 0; motion_lost(); gamepad_touch_release(); buttons = 0; for (int i = 0; i < 4; i++) { sticks[i] = 128; raw_axis[i] = 0; }
}
static void pad_choose(SDL_Gamepad **pp) {   /* (UI-02b) open the chosen controller, else the first connected one */
	int n = 0; SDL_JoystickID *ids = SDL_GetGamepads(&n);
	const char *names[16]; const int m = n < 16 ? n : 16;
	for (int i = 0; i < m; i++) { const char *nm = SDL_GetGamepadNameForID(ids[i]); names[i] = nm ? nm : ""; }
	const int k = device_pick(names, m, pad_want);
	const SDL_JoystickID want = k >= 0 ? ids[k] : 0, cur = *pp ? SDL_GetGamepadID(*pp) : 0;
	if (want != cur) {
		pad_close(pp);
		if (want && (*pp = SDL_OpenGamepad(want)) != 0) {
			__atomic_store_n(&pad_connected, 1, __ATOMIC_RELAXED);
			/* a DS4/DualSense's gyroscope and accelerometer stream only once asked for (SDL's HIDAPI driver) */
			int g = SDL_GamepadHasSensor(*pp, SDL_SENSOR_GYRO) && SDL_SetGamepadSensorEnabled(*pp, SDL_SENSOR_GYRO, true);
			int a = SDL_GamepadHasSensor(*pp, SDL_SENSOR_ACCEL) && SDL_SetGamepadSensorEnabled(*pp, SDL_SENSOR_ACCEL, true);
			pad_gyro = g && a;
			fprintf(stderr, "gamepad: %s%s%s%s\n", SDL_GetGamepadName(*pp) ? SDL_GetGamepadName(*pp) : "?", SDL_GetNumGamepadTouchpads(*pp) > 0 ? ", touchpad" : "", pad_gyro ? ", gyro" : "",
			        pad_want[0] ? (device_present(names, m, pad_want) ? " (the chosen one)" : " (the chosen one isn't connected: the first one instead)") : "");
		}
	}
	SDL_free(ids);
}
int window_gamepad_connected(void) { return __atomic_load_n(&pad_connected, __ATOMIC_RELAXED) || (active && SDL_HasGamepad()); }
/* keyboard or mouse tried to play the game in the PS TV layout, a controller's only: the notice why, once a run */
static int kbm_pstv_said;
static void kbm_used(void) {
	if (kbm_pstv_said || !display_pstv_active()) return;
	kbm_pstv_said = 1;
	overlay_toast_titled("Controller layout", "The PS TV layout is for a controller: the bound keys play it, the mouse doesn't. For the mouse, choose touch controls when the game starts (or [F10] > Game > Controller layout).", 10.0);
}
static void pad_resync(SDL_Gamepad *pad) {   /* L and R as held now (the menu closing): no event says so */
	for (int k = 0; k < 2; k++) ptrig[k] = pad && SDL_GetGamepadAxis(pad, k ? SDL_GAMEPAD_AXIS_RIGHT_TRIGGER : SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 12000;
	for (int k = 0; k < 2; k++) if (pad) pad_main(pad, k, pad_phys_down(pad, pad_map[PADB_L + k]));   /* (on whatever button each is bound -- PAD-MAP) */
}

typedef struct { void *(*fn)(void *); void *arg; } Game;
static void *game_main(void *p) { Game *g = p; g->fn(g->arg); return 0; }

/* (re)create the GPU-side texture + transfer buffer that the CPU frame is uploaded into, when its
 * size changes; returns 0 if the GPU texture isn't ready (e.g. device/window not yet claimed) */
static SDL_GPUTexture *src_tex;
static SDL_GPUTransferBuffer *xfer;
static uint32_t stw, sth;
static int ensure_src_texture(uint32_t w, uint32_t h) {
	if (src_tex && stw == w && sth == h) return 1;
	if (src_tex) SDL_ReleaseGPUTexture(gpu, src_tex);
	if (xfer) SDL_ReleaseGPUTransferBuffer(gpu, xfer);
	SDL_GPUTextureCreateInfo tci = {
		.type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
		.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1,
		.sample_count = SDL_GPU_SAMPLECOUNT_1,
	};
	src_tex = SDL_CreateGPUTexture(gpu, &tci);
	SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 4 * w * h };
	xfer = src_tex ? SDL_CreateGPUTransferBuffer(gpu, &xci) : 0;
	stw = w; sth = h;
	return src_tex && xfer;
}

/* run fn(arg) as the game; with a window, on its own thread while this one shows frames */
void window_run(void *(*fn)(void *), void *arg) {
	thread_place_window();
	const char *hl = getenv("RECOMP_HEADLESS");
	if ((hl && *hl && *hl != '0') || !SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
		if (!(hl && *hl && *hl != '0')) fprintf(stderr, "no window (%s): running headless\n", SDL_GetError());
		/* RECOMP_GFX=gpu needs an SDL_GPUDevice even here: gfx_gpu.c never presents to a window
		 * swapchain (window.c's own present loop below does that, for the software backend's
		 * frame, and isn't reached in headless mode) -- it only renders into its own offscreen
		 * colour/depth textures and reads them back for RECOMP_SHOT/window_present, neither of
		 * which needs a window. SDL_GPU itself still needs SDL_INIT_VIDEO initialised. */
		extern void *gfx_gpu_create_device(void);
		if (SDL_Init(SDL_INIT_VIDEO)) gpu = gfx_gpu_create_device();
		fn(arg);
		return;
	}
	int scale = getenv("RECOMP_SCALE") ? atoi(getenv("RECOMP_SCALE")) : 1;
	if (scale < 1) scale = 1;
	{ const char *name = getenv("RECOMP_GAME_NAME"); win = SDL_CreateWindow(name && *name ? name : "Project Nativ", 960 * scale, 544 * scale, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY); }
	if (!win) fprintf(stderr, "    window: SDL window creation failed: %s\n", SDL_GetError());
	startup_milestone("sdl-window-selesai");
	{	/* the app icon (assets/brand): the install's, as vitarecomp run names it (an AppImage's moves on every start), else
		 * the one the build saw */
		const char *ip = getenv("RECOMP_ICON");
#ifdef RECOMP_ICON
		if (!ip) ip = RECOMP_ICON;
#endif
		SDL_Surface *icon = ip ? SDL_LoadPNG(ip) : NULL; if (icon) { SDL_SetWindowIcon(win, icon); SDL_DestroySurface(icon); }
	}
	SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
	{ extern void *gfx_gpu_create_device(void); gpu = gfx_gpu_create_device(); }
	startup_milestone("gpu-device-selesai");
	if (gpu) {
		if (SDL_ClaimWindowForGPUDevice(gpu, win)) {
			fprintf(stderr, "    window: GPU swapchain claimed\n");
		} else {
			fprintf(stderr, "    window: GPU swapchain claim failed: %s\n", SDL_GetError());
			SDL_DestroyGPUDevice(gpu);
			gpu = NULL;
		}
	}
	if (gpu) {
		/* the swapchain's present mode. On Vulkan, mailbox where the display has it: with vsync (fifo) this loop's submit
		 * waits for the swapchain image on the GPU's one queue, and every scene the game submits after it waits out the
		 * refresh too. Killzone's CPU reads of its exposure target waited ~6 ms each: 40 fps windowed against 66 headless
		 * (RTX laptop, 2026-10-26), 47 with mailbox. Mailbox doesn't block, so this loop paces itself (self_paced, below).
		 * Metal blocks the CPU in nextDrawable instead, not the queue: vsync there. Android: vsync (platform_defaults.h). RECOMP_PRESENT_MODE=fifo|mailbox|immediate */
		char pm_set[16];
		const char *pe = getenv("RECOMP_PRESENT_MODE"), *dv = SDL_GetGPUDeviceDriver(gpu);
		if (!pe) { settings_str("present_mode", "", pm_set, sizeof pm_set); if (pm_set[0]) pe = pm_set; }   /* (U9: the menu's Presentation choice, read at start; RECOMP_PRESENT_MODE still wins) */
		/* (with mailbox, Killzone at 3x and 21:9 lost the device in about half its runs: the FRAGCOLOR copy, a blit since,
		 * gfx_gpu.c fetch_blit) */
		SDL_GPUPresentMode pm = pe ? (!strcmp(pe, "immediate") ? SDL_GPU_PRESENTMODE_IMMEDIATE : !strcmp(pe, "mailbox") ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_VSYNC)
		                           : DEFAULT_VULKAN_MAILBOX && dv && !strcmp(dv, "vulkan") ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_VSYNC;
		if (pm != SDL_GPU_PRESENTMODE_VSYNC && SDL_WindowSupportsGPUPresentMode(gpu, win, pm) && SDL_SetGPUSwapchainParameters(gpu, win, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, pm)) self_paced = 1;
		present_mode_v = !self_paced ? "vsync" : pm == SDL_GPU_PRESENTMODE_MAILBOX ? "mailbox" : "immediate";
		fprintf(stderr, "    window: present mode %s\n", present_mode_v);
	}
	/* frames the swapchain may have queued for presentation (SDL's default 2): each one is a refresh
	 * between a game's flip and the screen. 1 here -- with the frame picked after the drawable wait
	 * (the present loop) -- is the Vita's single flip; games time their audio against that (Uncharted's
	 * cutscene dialogue ran ~47 ms ahead of the mouths with 2 and the frame picked first, 2026-10-09).
	 * settings "frames_in_flight" 1..3 (RECOMP_FRAMES_IN_FLIGHT wins) */
	if (gpu) {
		frames_in_flight = getenv("RECOMP_FRAMES_IN_FLIGHT") ? atoi(getenv("RECOMP_FRAMES_IN_FLIGHT")) : settings_int("frames_in_flight", 1);
		if (frames_in_flight < 1) frames_in_flight = 1; if (frames_in_flight > 3) frames_in_flight = 3;
		if (!SDL_SetGPUAllowedFramesInFlight(gpu, (Uint32)frames_in_flight)) { fprintf(stderr, "frames in flight %d refused (%s): SDL's 2\n", frames_in_flight, SDL_GetError()); frames_in_flight = 2; }
	}
	if (!gpu) fprintf(stderr, "    window: GPU presentation unavailable\n");
	/* the overlay's own settings (its Display page), read once here the same way render_scale_init
	 * (gfx_gpu.c) reads "render_scale": the environment doesn't override these two, there being no
	 * scripted test that cares what the window looks like */
	{ char b[16]; settings_str("aspect", "fit", b, sizeof b);
	  aspect_mode = ASPECT_FIT;
	  if (strcmp(b, "fit")) {   /* migration: stretch/fill -> Pas, once, logged */
		fprintf(stderr, "    window: aspect %s -> fit (Pas dipaksa; Hor+ is the one aspect setting)\n", b);
		settings_set_str("aspect", "fit"); settings_save();
	  } }
#ifdef __ANDROID__
	SDL_SetWindowFullscreen(win, true);   /* (a device: the whole screen, the system bars hidden -- no window to have) */
#else
	{	const int fs = window_fullscreen_flag >= 0 ? window_fullscreen_flag : settings_int("fullscreen", 0);   /* (the game's --fullscreen / --windowed: this run only) */
		if (fs) SDL_SetWindowFullscreen(win, true);
		fs_flag_pending = fs && !settings_int("fullscreen", 0);   /* (its fullscreen event isn't the player's choice: not saved) */
	}
#endif
	/* Senran v76 (Hor+ gepeng): seed the window pixel size BEFORE the game thread
	 * starts. window_aspect_widen("window") read win_pw/win_ph, which only the
	 * present loop set -- a camera constructed before the first present got
	 * k=1 (native aspect stored), then present stretched it to the window:
	 * stretched/gepeng, no POV gain. Seeding here makes the camera hook and
	 * present agree on k from the first construction. */
	{ int pw = 0, ph = 0; if (win && SDL_GetWindowSizeInPixels(win, &pw, &ph) && pw > 0 && ph > 0) { win_pw = (uint32_t)pw; win_ph = (uint32_t)ph; } window_aspect_seed_applied(); fprintf(stderr, "    window: pixel size seeded %dx%d (aspect desired/applied k %.4f)\n", pw, ph, window_aspect_widen()); }
	startup_milestone("swapchain-siap");
	SDL_Gamepad *pad = 0;
	int pad_back = 0, pad_start = 0, pad_combo_latch = 0, pad_start_solo = 0;   /* (U12c) solo: Start pressed and released with no Select */
	uint64_t last_overlay_t = 0;
	int command_error_logged = 0, acquire_error_logged = 0, submit_error_logged = 0;
	int first_frame_submitted = 0;
	active = 1;
	Game g = {fn, arg};
	pthread_t t;
	pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 64u << 20);
	pthread_create(&t, &at, game_main, &g);
	startup_milestone("guest-thread-mulai");
	/* v176 deferral startup satu variabel: overlay_init digeser
	 * sesudah guest thread mulai, tetap di thread window dan
	 * selesai sebelum event/present loop pertama. Seed Hor+,
	 * swapchain, fullscreen tetap sebelum guest. Overlay yang
	 * sama, nol potong visual; guest poll overlay null-safe
	 * selama init. Gain diukur guest-thread-mulai ->
	 * overlay-init-selesai + scene0/frame pertama vs v174. */
	if (gpu) overlay_init(gpu, win, SDL_GetGPUSwapchainTextureFormat(gpu, win));
	startup_milestone("overlay-init-selesai");
	for (;;) {
		SDL_Event e;
		finger_script();
		osb_macro_tick();   /* v123: Frantic/Aerial step 2 at its delay, no finger event needed */
		while (SDL_PollEvent(&e)) {
			/* _exit, not SDL_Quit()+exit(): the game thread is still running and may be mid-call
			 * into SDL (audio_output, window_present) or guest code; tearing down SDL subsystems
			 * out from under it raced into a SIGSEGV at a null host function pointer. The OS
			 * reclaims everything on process exit; skip the unsafe graceful-shutdown step. */
			/* (a close request asks first: the quit card, overlay.cpp; a second one while it's up quits) */
			if (e.type == SDL_EVENT_QUIT && !overlay_quit_confirm()) { extern void host_summary(const char *why); extern void gfx_gpu_quit(void); host_summary("window closed"); gfx_gpu_quit(); _exit(0); }   /* the import histogram and the stubbed-import list land in the log */
			if (e.type == SDL_EVENT_QUIT) { buttons = 0; touch_down = 0; gamepad_touch_release(); continue; }
			/* fullscreen however it was entered or left -- the window's own button (macOS's green one), the OS's
			 * shortcut, the menu -- is the setting: the next game starts the same way */
			if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED && e.window.data1 > 0 && e.window.data2 > 0) { win_pw = (uint32_t)e.window.data1; win_ph = (uint32_t)e.window.data2; }   /* v76: keep Hor+ k current before present */
			if (e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN && fs_flag_pending) fs_flag_pending = 0;   /* (the start's --fullscreen taking effect) */
			else if ((e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || e.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) && settings_int("fullscreen", 0) != (e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN)) {
				settings_set_int("fullscreen", e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN); settings_save();
			}
			/* the overlay itself: always live, open or not, so it can always be reached and always
			 * closed. Opening (or re-opening by the same gamepad combo) clears whatever buttons/touch
			 * were down so the game never sees them as still held on resume. */
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && (e.key.key == SDLK_F10 || e.key.key == SDLK_AC_BACK)) { overlay_toggle();   /* (AC_BACK: Android's Back button, main.c's android_start) */ if (overlay_is_open()) { buttons = 0; touch_down = 0; gamepad_touch_release(); } }
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_ESCAPE) { if (overlay_is_open()) { if (!overlay_modal_open()) overlay_close(); } else overlay_bar_dismiss(); }   /* (closed: Escape hides the menu bar and its menus; a modal up: it cancels instead -- U6) */
			/* the PS button's row (Guide by default; PAD-MAP: any button, a trigger too) -- not while the menu takes a binding */
			{	int ps = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && pad_map[PADB_PS] >= 0 && e.gbutton.button == pad_map[PADB_PS];
				if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (pad_map[PADB_PS] == PAD_TRIGGER_LEFT || pad_map[PADB_PS] == PAD_TRIGGER_RIGHT)
				    && e.gaxis.axis == (pad_map[PADB_PS] == PAD_TRIGGER_LEFT ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) {
					static int was[2]; const int k = pad_map[PADB_PS] == PAD_TRIGGER_RIGHT, now = was[k] ? e.gaxis.value > 8000 : e.gaxis.value > 12000;
					ps = now && !was[k]; was[k] = now;
				}
				if (ps && !overlay_pad_capturing()) { overlay_toggle(); if (overlay_is_open()) { buttons = 0; touch_down = 0; gamepad_touch_release(); } }
			}
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK) pad_back = 1;
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_UP && e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK) { pad_back = 0; pad_combo_latch = 0; }
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_START) { pad_start = 1; pad_start_solo = !pad_back; }
			/* (U12c) Start alone, with the menu up, resumes (Start+Select opened it; a chord's Start never counts) */
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_UP && e.gbutton.button == SDL_GAMEPAD_BUTTON_START) {
				if (pad_start_solo && overlay_is_open() && !overlay_modal_open()) overlay_close();
				pad_start = 0; pad_combo_latch = 0; pad_start_solo = 0;
			}
			/* Start + Select (Back on an Xbox pad, Create/Share on a DualSense), either order: the menu opens or closes
			 * (for pads whose PS / Guide button the system keeps, e.g. the Game Bar or Steam) */
			if (pad_back && pad_start && !pad_combo_latch) { pad_combo_latch = 1; pad_start_solo = 0; overlay_toggle(); if (overlay_is_open()) { buttons = 0; touch_down = 0; gamepad_touch_release(); } }
			/* (INTRO-01) the first-start touch card: a key or a pad button that isn't part of a touch ends it, and reaches
			 * nothing else (the game is paused under it; before, only a touch, Esc or F10 did, and a player pressing keys
			 * saw a game that seemed hung) */
			if (!overlay_is_open() && overlay_intro_up() && ((e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)) {
				int skip;
				if (e.type == SDL_EVENT_KEY_DOWN) {
					const SDL_Keycode k = e.key.key;
					const int what = (k == SDLK_LALT || k == SDLK_RALT) ? INTRO_K_ALT
					               : (k == SDLK_LCTRL || k == SDLK_RCTRL || k == SDLK_LSHIFT || k == SDLK_RSHIFT || k == SDLK_LGUI || k == SDLK_RGUI) ? INTRO_K_MODIFIER : INTRO_K_OTHER;
					skip = intro_press_skips(INTRO_KEY, what, 0);
				} else {
					const int b = e.gbutton.button;
					const int row = pad_bind_find(pad_map, b);   /* (PAD-MAP: the touch cursor's pair, on whatever buttons it is bound) */
					skip = intro_press_skips(INTRO_PAD, (row == PADB_L2 || row == PADB_R2) ? INTRO_B_SHOULDER : INTRO_B_OTHER, cur_mode != 0);
				}
				if (skip) { overlay_intro_skip(); continue; }
			}
			/* exclusive while open: the menu gets every key/mouse/gamepad event instead of the game
			 * (which is paused anyway -- display.c) */
			if (overlay_is_open()) { overlay_process_event(&e); continue; }
			/* the save-data dialog waiting on the player (overlay_dialog_active): it has the keys and the mouse;
			 * the game is polling the dialog, not the pad */
			if (overlay_dialog_active()) {
				/* (SAVEDLG-TOUCH) the on-screen buttons are its controller (dialog_finger); a finger elsewhere reaches it
				 * as SDL's touch mouse */
				if (e.type == SDL_EVENT_FINGER_DOWN || e.type == SDL_EVENT_FINGER_MOTION || e.type == SDL_EVENT_FINGER_UP || e.type == SDL_EVENT_FINGER_CANCELED) { dialog_finger(&e); continue; }
				if (dialog_touch_mouse_on_osb(&e)) continue;
				overlay_process_event(&e); continue;
			}
			/* closed: ImGui still sees the mouse (and the window's focus/enter/leave), so the menu bar can
			 * show on a hover at the top edge; a press or a move it has claimed (the pointer over the bar,
			 * a menu or the pull tab, as of the last frame drawn) never becomes a touch below. A release
			 * always falls through: letting a touch go is never wrong, and a click that began on the
			 * picture then dragged onto the bar ends as the game's (ImGui doesn't claim a drag that began
			 * outside it: its MouseDownOwned). Keys and the pad stay the game's -- the bar is pointer-only. */
			if (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_MOUSE_WHEEL ||
			    e.type == SDL_EVENT_WINDOW_MOUSE_ENTER || e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE || e.type == SDL_EVENT_WINDOW_FOCUS_GAINED || e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
				overlay_process_event(&e);
				if (overlay_mouse_captured() && e.type != SDL_EVENT_MOUSE_BUTTON_UP) continue;
			}
			/* a touchscreen's fingers (screen_finger). SDL also makes the first finger the mouse (which == SDL_TOUCH_MOUSEID):
			 * that stops here, after the menu bar has seen it, so a tap never fires, looks, captures the mouse or switches
			 * the input to keyboard + mouse */
			if (e.type == SDL_EVENT_FINGER_DOWN || e.type == SDL_EVENT_FINGER_MOTION || e.type == SDL_EVENT_FINGER_UP || e.type == SDL_EVENT_FINGER_CANCELED) { screen_finger(&e); continue; }
			if ((e.type == SDL_EVENT_MOUSE_MOTION && e.motion.which == SDL_TOUCH_MOUSEID) || ((e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) && e.button.which == SDL_TOUCH_MOUSEID)) continue;
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F12) { extern void gfxcap_request(void); gfxcap_request(); fprintf(stderr, "capture requested (F12)\n"); }
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F1) metrics_osd_cycle();
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F5) {   /* a marker in the log: "that just happened" for a bug report (a doubled voice line, a glitch) */
				static int n; n++; extern uint64_t display_frames(void);
				fprintf(stderr, "user mark %d at frame %llu\n", n, (unsigned long long)display_frames());
				{ extern void gfx_gpu_history_save(int mark); gfx_gpu_history_save(n); }   /* and the frames before it (gfx_gpu.c: F5's frame history) */
				char b[48]; snprintf(b, sizeof b, "Mark %d at frame %llu", n, (unsigned long long)display_frames()); overlay_toast_titled("Marked in the log", b, 2.0);
			}
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F6) {   /* a VERIFY build's 60/30 A/B capture (verify.c sets window_f6) */
				if (window_f6) window_f6(); else fprintf(stderr, "F6: the A/B capture needs the verify build (vitarecomp build <title> verify)\n");
			}
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F9) {   /* a VERIFY build's hand-held count window (verify.c sets window_f9) */
				if (window_f9) window_f9(); else fprintf(stderr, "F9: count windows need the verify build (vitarecomp build <title> verify)\n");
			}
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F8) raw_look_toggle();   /* the experimental raw mouse look (hooks.c) */
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F4) { extern void gfx_gpu_fsr_toggle(void); gfx_gpu_fsr_toggle(); }   /* FSR 3.1 anti-aliasing off and on, live (RECOMP_FSR: gfx_gpu.c) */
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F7) { extern void camera_light_toggle(void); camera_light_toggle(); }   /* the rear camera's lamp (camera.c: Uncharted's hold-it-to-the-light puzzles) */
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F2) { extern void gfx_gpu_render_scale_cycle(void); gfx_gpu_render_scale_cycle(); }   /* the GPU backend's internal resolution, 1x -> 2x -> ... -> 6x, from the next frame */
			if ((e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) || e.type == SDL_EVENT_KEY_UP) {   /* the bound keys (kb_binds) */
				int i = kb_find(e.key.key), dn = e.type == SDL_EVENT_KEY_DOWN;
				if (i >= 0) {
					kb_binds[i].held = dn;
					if (kb_binds[i].bit) { if (dn) buttons |= kb_binds[i].bit; else buttons &= ~kb_binds[i].bit; }   /* (a PS TV layout too: its L2 / R2 / L3 / R3 keys -- KB-MAP) */
					if (i == KB_PS && dn) { overlay_toggle(); if (overlay_is_open()) { buttons = 0; touch_down = 0; gamepad_touch_release(); } }   /* the PS button: the menu, as a pad's Guide */
					if (dn) { kbm_used(); kbm_auto = 1; snprintf(kbm_why, sizeof kbm_why, "the key %s", SDL_GetKeyName(e.key.key)); }
				}
			}
			if (e.type == SDL_EVENT_GAMEPAD_REMOVED && pad && SDL_GetGamepadID(pad) == e.gdevice.which) pad_close(&pad);
			if (e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED) pad_choose(&pad);   /* (UI-02b: the chosen one, else the first) */
			if (e.type == SDL_EVENT_GAMEPAD_ADDED) overlay_pad_added();   /* (HINT-01: its menu buttons, briefly) */
			if (e.type == SDL_EVENT_GAMEPAD_SENSOR_UPDATE) {
				if (e.gsensor.sensor == SDL_SENSOR_ACCEL) motion_feed_accel(e.gsensor.data, e.gsensor.sensor_timestamp);
				else if (e.gsensor.sensor == SDL_SENSOR_GYRO) motion_feed_gyro(e.gsensor.data, e.gsensor.sensor_timestamp);
			}
			if ((e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (e.gaxis.value > 16000 || e.gaxis.value < -16000))) osb_other_input();   /* (UI-01n: auto hides the on-screen buttons) */
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (e.gaxis.value > 16000 || e.gaxis.value < -16000))) {
				kbm_auto = 0; snprintf(kbm_why, sizeof kbm_why, e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ? "pad button %d" : "pad axis %d", e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ? e.gbutton.button : e.gaxis.axis);
			}   /* the pad in hand: auto's choice */
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK) motion_recenter();   /* R3 (the Vita has no stick clicks): the gyro's heading becomes straight ahead */
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
				pad_press(pad, e.gbutton.button, e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);   /* (PAD-MAP: by the row it is bound to) */
			}
			if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) {
				/* a trigger is pressed past ~37%, released under ~24% (no chatter at the edge) */
				const int k = e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, was = ptrig[k];
				if (!was && e.gaxis.value > 12000) ptrig[k] = 1;
				else if (was && e.gaxis.value < 8000) ptrig[k] = 0;
				if (ptrig[k] != was) pad_press(pad, k ? PAD_TRIGGER_RIGHT : PAD_TRIGGER_LEFT, ptrig[k]);   /* (PAD-MAP: a trigger is a button of the mapping) */
			}
			if (e.type == SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN || e.type == SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION || e.type == SDL_EVENT_GAMEPAD_TOUCHPAD_UP) {
				int f = e.gtouchpad.finger;
				if (e.gtouchpad.touchpad == 0 && f >= 0 && f < TP_FINGERS) {
					if (e.type == SDL_EVENT_GAMEPAD_TOUCHPAD_UP) tp_down[f] = 0;
					else {
						if (e.type == SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN || !tp_down[f]) tp_port[f] = rb_held;   /* the panel is chosen as the finger lands */
						float u = e.gtouchpad.x < 0 ? 0 : e.gtouchpad.x > 1 ? 1 : e.gtouchpad.x, v = e.gtouchpad.y < 0 ? 0 : e.gtouchpad.y > 1 ? 1 : e.gtouchpad.y;
						tp_x[f] = clampi((int)(u * 1920.f), 0, 1919);
						tp_y[f] = tp_port[f] ? clampi(REAR_Y0 + (int)(v * (REAR_Y1 - REAR_Y0 + 1)), REAR_Y0, REAR_Y1) : clampi((int)(v * 1088.f), 0, 1087);
						tp_down[f] = 1;
					}
				}
			}
			/* the mouse moved for real over the picture while the pad had the input (auto mode): back to keyboard +
			 * mouse, so the capture returns at once -- it used to wait for a key, the pointer loose and stopping at
			 * the window's edges after any touch of the pad (Alt still frees it; a nudge under a few points doesn't count) */
			if (!rel_on && e.type == SDL_EVENT_MOUSE_MOTION && !overlay_mouse_captured() && settings_int("mouse_look", 1) &&
			    fabsf(e.motion.xrel) + fabsf(e.motion.yrel) > 3.0f && !(SDL_GetModState() & SDL_KMOD_ALT)) { kbm_auto = 1; snprintf(kbm_why, sizeof kbm_why, "the mouse, not captured"); }
			if (rel_on && (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP)) {   /* captured: the look, and R / L */
				if (e.type == SDL_EVENT_MOUSE_MOTION && now_us() - rel_since_us < 60000) continue;
				if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT && gesture_wanted()) {   /* a swipe: see window_touch_gesture_hint */
					gesture_drag = 1; touch_x = 960; touch_y = 544; touch_down = 1; gesture_t0 = now_us();
					fprintf(stderr, "    touch swipe: down (mouse, a gesture window)\n"); continue;
				}
				if (gesture_drag && e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) {
					fprintf(stderr, "    touch swipe: up after %.0f ms, moved %d,%d\n", (now_us() - gesture_t0) / 1e3, touch_x - 960, touch_y - 544);
					gesture_drag = 0; touch_down = 0; continue;
				}
				if (gesture_drag && e.type == SDL_EVENT_MOUSE_MOTION) {   /* the touch follows the motion, 2.5 panel pixels a mouse unit (a short flick crosses a good part of the panel); the camera stays */
					touch_x = clampi(touch_x + (int)lroundf(e.motion.xrel * 2.5f), 0, 1919); touch_y = clampi(touch_y + (int)lroundf(e.motion.yrel * 2.5f), 0, 1087);
					continue;
				}
				if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT && twist_wanted() && !twist_pad) {   /* a twist: see window_touch_twist_hint */
					twist_drag = 1; twist_ang = 0; twist_place(0); twist_down = 1;
					fprintf(stderr, "    touch twist: grip (mouse)\n"); continue;
				}
				if (twist_drag && e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) {
					fprintf(stderr, "    touch twist: let go (mouse), turned %.0f deg\n", twist_ang * 57.29578f);
					twist_drag = 0; twist_down = 0; continue;
				}
				if (twist_drag && e.type == SDL_EVENT_MOUSE_MOTION) {   /* down turns clockwise: 0.4 degrees a mouse unit x "touch_twist_speed" */
					twist_ang += e.motion.yrel * 0.4f * (float)(M_PI / 180) * (float)settings_float("touch_twist_speed", 1.0);
					twist_place(twist_ang); continue;
				}
				if (e.type == SDL_EVENT_MOUSE_MOTION) {
					int qx = (int)lroundf(e.motion.xrel * 256.0f), qy = (int)lroundf(e.motion.yrel * 256.0f);
					__atomic_fetch_add(&mouse_dx_q8, qx, __ATOMIC_RELAXED); __atomic_fetch_add(&mouse_dy_q8, qy, __ATOMIC_RELAXED);
					look_dx_q8 += qx; look_dy_q8 += qy;
				} else {
					int dn = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
					if (e.button.button == SDL_BUTTON_LEFT) { kbm_lmb = dn; if (dn) buttons |= RTRIG; else buttons &= ~RTRIG; }
					if (e.button.button == SDL_BUTTON_RIGHT) { kbm_rmb = dn; if (dn) buttons |= LTRIG; else buttons &= ~LTRIG; }
				}
				continue;
			}
			int tx, ty;
			if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT && mouse_to_touch(e.button.x, e.button.y, 0, &tx, &ty)) { touch_x = tx; touch_y = ty; touch_down = 1; }   /* (a click on the bars touches nothing) */
			if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) touch_down = 0;
			if (e.type == SDL_EVENT_MOUSE_MOTION && touch_down && mouse_to_touch(e.motion.x, e.motion.y, 1, &tx, &ty)) { touch_x = tx; touch_y = ty; }
			/* the right button: the rear panel, at the same place on the picture (the rear panel's
			 * coordinates face the same way as the front's; it's shorter, so y clamps to its rows) */
			if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_RIGHT && mouse_to_touch(e.button.x, e.button.y, 0, &tx, &ty)) { mouse_rear_x = tx; mouse_rear_y = clampi(ty, REAR_Y0, REAR_Y1); mouse_rear_down = 1; }
			if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_RIGHT) mouse_rear_down = 0;
			if (e.type == SDL_EVENT_MOUSE_MOTION && mouse_rear_down && mouse_to_touch(e.motion.x, e.motion.y, 1, &tx, &ty)) { mouse_rear_x = tx; mouse_rear_y = clampi(ty, REAR_Y0, REAR_Y1); }
			if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && e.gaxis.axis < 4) { raw_axis[e.gaxis.axis] = e.gaxis.value; stick_set(e.gaxis.axis >> 1); }   /* (UI-04b: through the stick's curve) */
		}
		{	/* keyboard + mouse, once a loop: which scheme, the capture, WASD as the left stick, the look's stand-in */
			static uint64_t last; uint64_t t = now_us(); double dt = last ? (t - last) / 1e6 : 0; last = t;
			if (dt > 0.1) dt = 0.1;
			static int loaded; if (!loaded) { loaded = 1; kb_reload(); pad_reload(); }
			if (pad_rechoose) { pad_rechoose = 0; pad_choose(&pad); }   /* (UI-02b: "pad_device" read anew -- at start, and as the menu closes) */
			char mb[8]; const char *mode = settings_str("input_mode", "auto", mb, sizeof mb);
			int on = !strcmp(mode, "kbm") ? 1 : !strcmp(mode, "pad") ? 0 : kbm_auto;
			const int pstv = display_pstv_active();   /* the PS TV layout is a controller's only: no keyboard-and-mouse scheme, no capture */
			if (on && pstv) { kbm_used(); on = 0; }
			static int said;
			if (on != kbm_on) { extern uint64_t display_frames(void); fprintf(stderr, "    input: %s (%s%s, frame %llu)\n", on ? "keyboard and mouse" : "the controller", strcmp(mode, "auto") ? "Play with: " : "", strcmp(mode, "auto") ? mode : kbm_why[0] ? kbm_why : "start", (unsigned long long)display_frames()); }
			if (on && !kbm_on && !said) { said = 1; overlay_toast_titled("Keyboard & mouse", "The mouse looks and aims -- hold [Alt] for the cursor\nControls: [F10]", 6.0); }
			kbm_on = on;
			int want = (on || (window_raw_look() && !pstv)) && settings_int("mouse_look", 1) && !overlay_is_open() && !overlay_dialog_active() && win && (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS) && !(SDL_GetModState() & SDL_KMOD_ALT);
			/* SDL's own state, not just ours: the system can drop the capture behind our back (a focus change as
			 * the window opens, say) and rel_on then claimed a capture that wasn't there -- the pointer showed,
			 * left the window and stopped tracking at its edge. Re-applied whenever the two disagree. */
			if (win && want && rel_on && !SDL_GetWindowRelativeMouseMode(win)) {
				static int said; if (!said++) fprintf(stderr, "mouse: the capture was lost -- re-applied\n");
				SDL_SetWindowRelativeMouseMode(win, true); rel_since_us = now_us();
			}
			/* RECOMP_MOUSE_DIAG=1: once a second, the capture as we, SDL and the system see it -- for a capture
			 * that holds in one game and not another (the pointer stopping at the window's edge) */
			{
				static int diag = -1; if (diag < 0) diag = getenv("RECOMP_MOUSE_DIAG") != 0;
				static uint64_t last;
				if (diag && win && now_us() - last > 1000000) {
					last = now_us();
					float gx, gy, wx, wy; SDL_GetGlobalMouseState(&gx, &gy); SDL_GetMouseState(&wx, &wy);
					int px, py, ww, wh; SDL_GetWindowPosition(win, &px, &py); SDL_GetWindowSize(win, &ww, &wh);
					fprintf(stderr, "mouse: want %d rel_on %d sdl_rel %d kbm %d raw %d focus %d fullscreen %d | global %.0f,%.0f in-window %.0f,%.0f | window %d,%d %dx%d | pending %d,%d\n",
						want, rel_on, SDL_GetWindowRelativeMouseMode(win), on, window_raw_look(), !!(SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS),
						!!(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN), gx, gy, wx, wy, px, py, ww, wh,
						__atomic_load_n(&mouse_dx_q8, __ATOMIC_RELAXED) / 256, __atomic_load_n(&mouse_dy_q8, __ATOMIC_RELAXED) / 256);
				}
			}
			if (want != rel_on && win) {
				if (!SDL_SetWindowRelativeMouseMode(win, want) && want) fprintf(stderr, "mouse: capture refused: %s\n", SDL_GetError());
				if (want) rel_since_us = now_us();   /* (the capture's first motion can carry the pointer's jump to the centre: dropped) */
				if (!want) { if (gesture_drag) { gesture_drag = 0; touch_down = 0; } if (twist_drag) { twist_drag = 0; twist_down = twist_pad; } if (kbm_lmb) buttons &= ~RTRIG; if (kbm_rmb) buttons &= ~LTRIG; kbm_lmb = kbm_rmb = 0; __atomic_store_n(&mouse_dx_q8, 0, __ATOMIC_RELAXED); __atomic_store_n(&mouse_dy_q8, 0, __ATOMIC_RELAXED); }
				rel_on = want;
			}
			tilt_section_update();
			if (dt > 0) {   /* the motion sensor's source, and the virtual pad's tilt */
				/* keyboard + mouse, or a pad without a gyro: the virtual pad; a pad with one in hand: its gyro. A change
				 * mid-section glides (motion.c) and the virtual tilt carries on from the angle the game was reading. */
				float roll;
				if (motion_use_virtual(on || !pad_gyro, &roll)) tilt = roll > TILT_MAX ? TILT_MAX : roll < -TILT_MAX ? -TILT_MAX : roll;
				float want = 0;
				if (tilt_section && !overlay_is_open()) {
					if (on) want = (float)(kb_binds[KB_MOVE_RIGHT].held - kb_binds[KB_MOVE_LEFT].held) * TILT_MAX;   /* A / D: eased toward a full tilt while held */
					else if (!pad_gyro) { float sx = (sticks[0] - 127.5f) / 127.5f; if (fabsf(sx) < 0.12f) sx = 0; want = sx * TILT_MAX; }   /* the left stick, analog */
				}
				tilt += (want - tilt) * (float)(1.0 - exp(-dt / (on ? 0.12 : 0.06)));   /* (out of a section: back to level) */
				motion_feed_virtual(tilt, SDL_GetTicksNS());   /* (dropped unless the virtual pad is the source) */
			}
			if (on && !overlay_is_open()) {
				{ uint8_t lx, ly; kb_stick(kb_binds[KB_MOVE_UP].held, kb_binds[KB_MOVE_DOWN].held, kb_binds[KB_MOVE_LEFT].held, kb_binds[KB_MOVE_RIGHT].held, &lx, &ly); sticks[0] = lx; sticks[1] = ly; }   /* (the left stick's keys: W A S D) */
				/* the look's stand-in: no raw-look hook has taken the motion lately -- counts per second
				 * as a right-stick deflection (about 900 counts/s full tilt at sensitivity 1), eased over ~8 ms */
				static float vx, vy;
				int raw = t - raw_taken_us < 300000;
				float tx = 0, ty = 0;
				if (rel_on && !raw && dt > 0) {
					float g = window_mouse_sens() / 900.0f / (float)dt;
					tx = look_dx_q8 / 256.0f * g; ty = look_dy_q8 / 256.0f * g * (window_mouse_invert() ? -1.0f : 1.0f);
					tx = tx > 1 ? 1 : tx < -1 ? -1 : tx; ty = ty > 1 ? 1 : ty < -1 ? -1 : ty;
				} else if (rel_on && raw) {
					/* a raw-look hook has the motion: only a nudge just past the game's dead zone on a frame the
					 * mouse moved, so a camera update the game runs only while the stick is deflected still runs
					 * (Uncharted's uc_camera_yaw, hooks.c) -- the turn itself is the hook's. Here, before the
					 * game's pad read: a nudge written after it (an IHOOK past the read) is overwritten unseen. */
					const float n = 0.0f;   /* (off: the hook sets the game's own "stick deflected" flag itself -- hooks.c uc_pad_nudge) */
					tx = look_dx_q8 > 0 ? n : look_dx_q8 < 0 ? -n : 0;
					ty = (look_dy_q8 > 0 ? n : look_dy_q8 < 0 ? -n : 0) * (window_mouse_invert() ? -1.0f : 1.0f);
				}
				look_dx_q8 = look_dy_q8 = 0;
				float a = dt > 0 ? (float)(dt / 0.008) : 1; if (a > 1) a = 1;   /* (eased over ~8 ms: one display frame's jitter, no more) */
				vx += (tx - vx) * a; vy += (ty - vy) * a;
				/* past the game's own radial dead zone: a slow mouse is a small deflection, which the stick
				 * curve would swallow -- start the motion at the dead zone's edge ("mouse_deadzone", the
				 * fraction of full tilt the game ignores; RECOMP_MOUSE_DEADZONE from a game's conf) */
				float ox = vx, oy = vy, m = sqrtf(vx * vx + vy * vy);
				if (m > 0.002f) {
					static float dz = -1; if (dz < 0) { const char *e = getenv("RECOMP_MOUSE_DEADZONE"); dz = (float)settings_float("mouse_deadzone", e ? atof(e) : 0.2); }
					float m2 = dz + m * (1 - dz); if (m2 > 1) m2 = 1;
					ox = vx * m2 / m; oy = vy * m2 / m;
				} else ox = oy = 0;
				sticks[2] = (uint8_t)lroundf(127.5f + ox * 127.5f); sticks[3] = (uint8_t)lroundf(127.5f + oy * 127.5f);
				/* the right stick's keys (I J K L): held, they are the stick, over the mouse (KB-MAP) */
				uint8_t rx, ry;
				if (kb_stick(kb_binds[KB_LOOK_UP].held, kb_binds[KB_LOOK_DOWN].held, kb_binds[KB_LOOK_LEFT].held, kb_binds[KB_LOOK_RIGHT].held, &rx, &ry)) { sticks[2] = rx; sticks[3] = ry; vx = vy = 0; }
			} else if (pstv && !overlay_is_open()) {
				/* a PS TV layout (a controller's: no mouse): a stick's keys held are that stick, over the pad's (KB-MAP) */
				static int was[2];
				for (int s2 = 0; s2 < 2; s2++) {
					const int b0 = s2 ? KB_LOOK_UP : KB_MOVE_UP;   /* (up, down, left, right in kb_bind.h's order) */
					uint8_t sx, sy; const int on2 = kb_stick(kb_binds[b0].held, kb_binds[b0 + 1].held, kb_binds[b0 + 2].held, kb_binds[b0 + 3].held, &sx, &sy);
					if (on2) { sticks[2 * s2] = sx; sticks[2 * s2 + 1] = sy; }
					else if (was[s2]) sticks[2 * s2] = sticks[2 * s2 + 1] = 128;   /* (let go: back to centre; the pad's next motion writes its own) */
					was[s2] = on2;
				}
			}
		}
		{	/* a gesture window: a right-stick flick swipes (see flick_down) */
			static int armed = 1; static uint64_t t0; static float fx, fy;
			if (pad && gesture_wanted() && !cur_mode && !touchpad_active() && !overlay_is_open()) {
				float ax = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX) / 32767.f, ay = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY) / 32767.f, mag = sqrtf(ax * ax + ay * ay);
				if (!flick_down && armed && mag > 0.6f) { flick_down = 1; armed = 0; t0 = now_us(); fx = ax / mag; fy = ay / mag; flick_x = 960; flick_y = 544; fprintf(stderr, "    touch swipe: right-stick flick %.2f,%.2f\n", fx, fy); }
				if (mag < 0.3f) armed = 1;
			}
			if (flick_down) {
				double q = (now_us() - t0) / 80000.0;
				if (q >= 1.25) flick_down = 0;   /* (held at the end a moment, then lifted) */
				else { if (q > 1) q = 1; flick_x = clampi(960 + (int)lround(fx * 450 * q), 0, 1919); flick_y = clampi(544 + (int)lround(fy * 450 * q), 0, 1087); }
			}
		}
		{	/* a twist (see window_touch_twist_hint): the sticks are two thumbs on the wheel -- a finger 400 points out from the
			 * centre at full tilt, at the centre inside a 0.15 deadzone (a stick at rest jittering the line would creep the
			 * valve: it takes the turns its way and drops the others); down past 0.35 on either stick, up below 0.2 on both */
			const int w = twist_wanted() && !overlay_is_open();
			if (!w) { twist_drag = 0; twist_pad = 0; }
			else if (pad && !cur_mode && !touchpad_active() && !twist_drag) {
				float v[2][2], mx = 0;
				for (int st = 0; st < 2; st++) {
					float ax = SDL_GetGamepadAxis(pad, st ? SDL_GAMEPAD_AXIS_RIGHTX : SDL_GAMEPAD_AXIS_LEFTX) / 32767.f;
					float ay = SDL_GetGamepadAxis(pad, st ? SDL_GAMEPAD_AXIS_RIGHTY : SDL_GAMEPAD_AXIS_LEFTY) / 32767.f;
					float m = sqrtf(ax * ax + ay * ay); if (m > mx) mx = m;
					if (m < 0.15f) ax = ay = 0; else if (m > 1) { ax /= m; ay /= m; }
					v[st][0] = ax; v[st][1] = ay;
				}
				if (!twist_pad && mx > 0.35f) { twist_pad = 1; fprintf(stderr, "    touch twist: grip (sticks)\n"); }
				else if (twist_pad && mx < 0.2f) { twist_pad = 0; fprintf(stderr, "    touch twist: let go (sticks)\n"); }
				if (twist_pad) for (int i = 0; i < 2; i++) { twist_x[i] = clampi(960 + (int)lroundf(v[i][0] * 400), 0, 1919); twist_y[i] = clampi(544 + (int)lroundf(v[i][1] * 400), 0, 1087); }
			} else twist_pad = 0;
			twist_down = twist_pad || twist_drag;
			static int was, shown;   /* the prompt, the first few valves of a session */
			if (w && !was && shown < 3) { shown++; overlay_toast_titled("Two-finger turn", kbm_on ? "Hold the left button and drag down / up" : "Push both sticks out and roll them", 4.0); }
			if (!w && was) fprintf(stderr, "    touch twist: the game stopped asking for it\n");
			was = w;
		}
		{	/* "Compiling shaders": the game waiting on shader or pipeline builds -- one wait past 300 ms, or over 150 ms of the
			 * last half second in waits (a level's first load: hundreds of ~50 ms ones) -- or a big batch building in the
			 * background for over a second: a badge instead of an unexplained freeze or pop-in */
			extern void gfx_gpu_build_status(double *wait_ms, double *total_ms, int *inflight);
			double wait_ms, total_ms; int inflight; gfx_gpu_build_status(&wait_ms, &total_ms, &inflight);
			static uint64_t busy_since, win_t; static double win_total; const uint64_t t = now_us();
			if (inflight < 16) busy_since = 0; else if (!busy_since) busy_since = t;
			static int burst; if (t - win_t >= 500000) { burst = total_ms - win_total > 150; win_t = t; win_total = total_ms; }
			if (wait_ms > 300 || burst || (busy_since && t - busy_since > 1000000))
				overlay_toast_titled("Compiling shaders", "Building this area's graphics for the first time", 0.6);
		}
		{	/* the bumper cursor: either stick moves it (both add up), full deflection crossing the panel's
			 * width in about 1.3 s times the "touch_cursor_speed" setting; a small deadzone each keeps it still at rest */
			static uint64_t last; uint64_t t = now_us(); double dt = last ? (t - last) / 1e6 : 0; last = t;
			if (dt > 0.1) dt = 0.1;
			if (cur_mode && pad && !overlay_is_open()) {
				int port = cur_mode - 1;
				float vx = 0, vy = 0, sv[2][2] = {{0, 0}, {0, 0}};   /* sv: each stick's own vector, past its deadzone */
				for (int st = 0; st < 2; st++) {   /* left stick, then right */
					float ax = SDL_GetGamepadAxis(pad, st ? SDL_GAMEPAD_AXIS_RIGHTX : SDL_GAMEPAD_AXIS_LEFTX) / 32767.f;
					float ay = SDL_GetGamepadAxis(pad, st ? SDL_GAMEPAD_AXIS_RIGHTY : SDL_GAMEPAD_AXIS_LEFTY) / 32767.f;
					float mag = sqrtf(ax * ax + ay * ay);
					if (mag > 0.12f) { float k = (mag - 0.12f) / (0.88f * mag); sv[st][0] = ax * k; sv[st][1] = ay * k; vx += ax * k; vy += ay * k; if (st) cur_used_r = 1; else cur_used_l = 1; }   /* rescaled past the deadzone */
				}
				if (!cur2_on && cur_used_l && cur_used_r && !touchpad_active()) {   /* both sticks in this hold: the second cursor splits off the first */
					cur2_on = 1; cur2_x[port] = cur_x[port]; cur2_y[port] = cur_y[port];
				}
				if (cur2_on) {   /* two cursors: the left stick steers the first, the right the second, free steering (no straight-line drawing) */
					if (!touchpad_active()) {
						const double v = 1500.0 * settings_float("touch_cursor_speed", 1.0) * dt;
						cur_x[port] = clampi(cur_x[port] + (int)lround(sv[0][0] * v), 0, 1919); cur_y[port] = clampi(cur_y[port] + (int)lround(sv[0][1] * v), port ? REAR_Y0 : 0, port ? REAR_Y1 : 1087);
						cur2_x[port] = clampi(cur2_x[port] + (int)lround(sv[1][0] * v), 0, 1919); cur2_y[port] = clampi(cur2_y[port] + (int)lround(sv[1][1] * v), port ? REAR_Y0 : 0, port ? REAR_Y1 : 1087);
					}
					vx = vy = 0;   /* (the one-cursor path below moves nothing) */
				}
				float vm = sqrtf(vx * vx + vy * vy); if (vm > 1) { vx /= vm; vy /= vm; }   /* both sticks together: no faster than one at full tilt */
				/* drawing (Cross held: the touch is down), the cursor goes in straight lines along
				 * "touch_cursor_draw_directions" (16) directions: it turns when the stick has pointed into another
				 * sector for 40 ms, so a swing through the directions between is a clean corner, and a stick let
				 * back to centre turns at once. A stick steers a cursor in curves -- rounded corners, overshoot,
				 * wobble -- and drawn shapes are judged on shape alone (Uncharted's "$1" matcher: stick-traced
				 * Z's and loops scored 0.48-0.62 where a mouse's scored 0.76, 2026-10-13); straight strokes with
				 * sharp corners are what a finger draws. 0: free steering while drawing too. Aiming (Cross up)
				 * stays free either way. Fractions of a point carry over between frames, so a line at 22.5
				 * degrees stays one at any speed. */
				static int draw_dir = -1, pend_dir = -1; static double pend_t, carry_x, carry_y;
				int ndir = settings_int("touch_cursor_draw_directions", 16);
				if (!cur_down || !(vx || vy)) { draw_dir = pend_dir = -1; }
				if (!cur_down) carry_x = carry_y = 0;
				if ((vx || vy) && !touchpad_active()) {
					double v = 1500.0 * settings_float("touch_cursor_speed", 1.0) * dt, mx = vx, my = vy;
					if (cur_down && ndir >= 4) {
						double step = 2 * M_PI / ndir, mag = sqrt((double)vx * vx + (double)vy * vy);
						int sec = (int)lround(atan2(vy, vx) / step); sec = ((sec % ndir) + ndir) % ndir;
						if (draw_dir < 0) draw_dir = sec;
						if (sec == draw_dir) pend_dir = -1;
						else { if (sec != pend_dir) { pend_dir = sec; pend_t = 0; } pend_t += dt; if (pend_t >= 0.04) { draw_dir = sec; pend_dir = -1; } }
						mx = cos(draw_dir * step) * mag; my = sin(draw_dir * step) * mag;
					}
					double nx = mx * v + carry_x, ny = my * v + carry_y;
					int ix = (int)lround(nx), iy = (int)lround(ny);
					if (cur_down) { carry_x = nx - ix; carry_y = ny - iy; }
					cur_x[port] = clampi(cur_x[port] + ix, 0, 1919);
					cur_y[port] = clampi(cur_y[port] + iy, port ? REAR_Y0 : 0, port ? REAR_Y1 : 1087);
				}
			}
		}
		{	/* the menu just closed (any way: F10, Escape, a pad combo, its Resume button): the sticks moved
			 * while it had the events -- a stick let go with the menu up would otherwise stay deflected */
			static int was_open; int open = overlay_is_open() || overlay_dialog_active();   /* (the save dialog too) */
			if (open && !was_open) { buttons = 0; touch_down = 0; gamepad_touch_release(); osb_pad_reset(&osb_dlg_fed);   /* (SAVEDLG-TOUCH: nothing held on them handed over yet) */ for (int i = 0; i < KB_N; i++) kb_binds[i].held = 0; overlay_input_lost(); }   /* let go of what was held as it opened (and ImGui of what it last saw held) */
			if (was_open && !open) {
				overlay_input_lost();   /* (a press that closed it -- Cross on Resume -- is released to the game: ImGui must not keep it held) */
				kb_reload(); pad_reload();   /* (the Controls page may have rebound keys, or the "L and R buttons" swap changed the pad's defaults) */
				for (int i = 0; i < 4; i++) raw_axis[i] = pad ? SDL_GetGamepadAxis(pad, (SDL_GamepadAxis)i) : 0;
				stick_set(0); stick_set(1);   /* (UI-04b; with no pad: 128, as before) */
				pad_resync(pad);   /* and L and R: one held through the menu sends no new event (the other pair, held through, waits for a new press) */
			}
			was_open = open;
		}
		if (overlay_wants_quit()) { extern void host_summary(const char *why); extern void gfx_gpu_quit(void); host_summary("window closed"); gfx_gpu_quit(); _exit(0); }
		if (overlay_wants_capture()) { extern void gfxcap_request(void); gfxcap_request(); fprintf(stderr, "capture requested (overlay)\n"); }


		if (!gpu) { SDL_Delay(1); continue; }
		/* Senran/Mali fix: do not re-present the same GPU frame (with the full-window FXAA/CAS
		 * post pass) at every refresh while the game is producing only a few frames a second.
		 * On a tile GPU that repeated 2400x1080 post/blit competes with the game's own scenes
		 * on the single queue and shows up as window_lock/acquire backpressure. The picture is
		 * unchanged: Android keeps the last presented buffer. Re-present at 10 Hz so the HUD,
		 * toasts and touch markers still update, and immediately for a new frame, the overlay
		 * or a dialog (v44: not for a touch press/release). RECOMP_REPRESENT=1 = old behaviour. */
		{
			static int represent = -1; static uint64_t last_present_us;
			if (represent < 0) { const char *e = getenv("RECOMP_REPRESENT"); represent = e && *e && *e != '0'; }
			const uint64_t now = now_us();
			if (!represent && gshow >= 0 && fg_pending_idx < 0 && !__atomic_load_n(&gnew, __ATOMIC_ACQUIRE) && !__atomic_load_n(&new_frame, __ATOMIC_ACQUIRE)
			    && !overlay_is_open() && !overlay_dialog_active() && !overlay_intro_up()
			    && last_present_us && now - last_present_us < 100000) { SDL_DelayPrecise(1000000); continue; }
			/* v43/v44 judder: v40 let a held finger re-present freely (window 35-50/s for a 30 fps
			 * game, mailbox hold quantized 1/2/3 refresh = goyang, plus extra blits). v43 still let
			 * a touch-signature change (press/release) bypass the 10 Hz cap -- an extra present
			 * between game frames, window/game ratio p90 1.15 in Nelliel's v43 log. v44: a present
			 * with no new game frame waits the full 100 ms whatever the fingers do; the highlight/
			 * knob update lands on the next game frame (30 Hz). Overlay/dialog/intro still bypass;
			 * RECOMP_REPRESENT=1 = the old free re-present. */
			last_present_us = now;
		}
		if (overlay_game_paused()) { extern void gfx_shader_prep_tick(void); gfx_shader_prep_tick(); }   /* (a paused game doesn't present: the shader warm-up steps on from here, its prep card's too) */
		if (fg_pending_idx < 0 && fg_phase == 0 && window_framegen_active() && window_framegen_mult() == 150
		    && !overlay_is_open() && !overlay_dialog_active() && !overlay_intro_up()
		    && __atomic_load_n(&gnew, __ATOMIC_ACQUIRE)) {
			/* Senran v90 framegen 1.5x phase 0: hold frame A, present nothing at
			 * its arrival; blend(prev,A,2/3) is due 11.1 ms after A's flip (the
			 * fg wait below), then phase 1 blends at once and owes the original.
			 * Only when the pair is blendable and the flip interval passes the
			 * gate; otherwise fall through to the plain present (resync). */
			int held = 0;
			pthread_mutex_lock(&lock);
			if (gnew && fg_prev_idx >= 0 && fg_prev_idx != gidx && gtex[fg_prev_idx] && gtex[gidx]
			    && gtw[fg_prev_idx] == gtw[gidx] && gth[fg_prev_idx] == gth[gidx]
			    && slot_movie[fg_prev_idx] == slot_movie[gidx]
			    && fabsf(slot_k[fg_prev_idx] - slot_k[gidx]) < 0.001f
			    && fg_gate(gready_us[gidx] - fg_prev_ready_us, display_frame_rate())) {
				if (gseq_shown && gseq > gseq_shown + 1) g_dropped += gseq - gseq_shown - 1;
				gseq_shown = gseq; gshow = gidx; gnew = 0; shown_slot = gshow;
				fg_pending_idx = gidx; fg_pending_kind = 2; fg_pending_prev_idx = fg_prev_idx;
				fg_pending_alpha = 2.0f / 3.0f;
				fg_pending_due_us = gready_us[gidx] + fg_out_period_us(display_frame_rate(), 150) / 2;
				fg_pin0 = fg_pending_prev_idx; fg_pin1 = fg_pending_idx;
				fg_prev_idx = gidx; fg_prev_ready_us = gready_us[gidx]; fg_phase = 1;
				fg_note_base(gready_us[gidx]);
				held = 1;
			}
			pthread_mutex_unlock(&lock);
			if (held) continue;   /* the fg wait presents the held blend at its due time */
		}
		if (self_paced && fg_pending_idx < 0) {   /* no vsync wait paces this loop: a present once the game has a new frame, else once a refresh (menus, the overlay); spinning presented ~1200 times a second and slowed the game (a pending framegen original waits on its due time just below instead) */
			const uint64_t period = (uint64_t)(1e6 / panel_refresh_hz());   /* actual Hz (Java on Android): SDL's mode is frozen pre-vote at 60 on a 120 Hz panel */
			/* Senran v84 anti-flicker pacing (mailbox): at GPU 95-100% a stall+burst could
			 * submit two presents inside one refresh; mailbox then replaces the first
			 * queued image before scanout (never displayed) and the next is held longer
			 * = blinking/judder. Hold a new-frame present until period-1ms after the
			 * previous submit; the frame pick below still takes the LATEST frame, so
			 * nothing stale is queued and guest swap interval is untouched (not
			 * hold-max1, not FIFO). Overlay/dialog/intro/framegen bypass. Setting
			 * present_pacing (default on) / RECOMP_PRESENT_MIN_INTERVAL=0 restores v83. */
			/* v90: with framegen active the min interval follows the OUTPUT
			 * period (capped by the panel), not the panel alone -- 45->90 and
			 * 60->120 submits must be allowed every 11.1/8.3 ms; margin is
			 * RECOMP_PRESENT_MARGIN_US (default -1000 = v84). */
			uint64_t pace_period = period;
			if (window_framegen_active()) { uint64_t op = fg_out_period_us(display_frame_rate(), window_framegen_mult());
				if (op && op < pace_period) pace_period = op; }
			/* vc217 Native 90/120 experimental (restored 2026-12-22): pace_period
			 * is min(panel period, framegen output period, native period) -- the
			 * same for the native rate itself, or present pacing would throttle
			 * submits to the panel period and a 90/120 Hz panel could never show them.
			 * On a slower panel the submits still go out at 90/120 and mailbox keeps the newest -- the
			 * panel caps unique frames displayed at its refresh (pacing log: panel Hz + base rate). */
			{ const int nr = display_frame_rate();
			  if (nr > 60) { uint64_t op = 1000000ull / (uint64_t)nr; if (op < pace_period) pace_period = op; } }
			if (present_pacing_on() && last_submit_us && pace_period > 2000
			    && (__atomic_load_n(&gnew, __ATOMIC_ACQUIRE) || __atomic_load_n(&new_frame, __ATOMIC_ACQUIRE))
			    && !overlay_is_open() && !overlay_dialog_active() && !overlay_intro_up()) {
				/* v92 hotfix: v91 passed (now,last_submit,period,margin) to a
				 * helper declared (last_submit,period,margin,now): period became
				 * last_submit_us (monotonic us since boot) and now became margin
				 * -1000, so due landed ~2x uptime in the future,
				 * so this window thread slept forever after 2 presents (black
				 * screen, no overlay/HUD/buttons) while guest+audio ran on. */
				const int64_t due = present_grid_on()
					? present_grid_due(&present_grid, (PresentGridDueArgs){
						.last_submit = (int64_t)last_submit_us,
						.period = pace_period,
						.margin = present_margin_us(),
						.now = (int64_t)now_us() })
					: (int64_t)last_submit_us + (int64_t)pace_period + present_margin_us();
				/* v92 belt-and-braces: a pacing wait may never exceed one
				 * period, whatever due computation produced. */
				const int64_t due_cap = (int64_t)now_us() + (int64_t)pace_period;
				const int64_t due_clamped = due > due_cap ? due_cap : due;
				const uint64_t wait0 = now_us();
				while ((int64_t)now_us() < due_clamped && !overlay_is_open() && !overlay_dialog_active() && !overlay_intro_up())
					SDL_DelayPrecise(250000);
				const uint64_t waited = now_us() - wait0;
				if (waited > 100) { pace_waits++; pace_wait_us += waited; if (waited > pace_wait_max_us) pace_wait_max_us = waited; }
			} else if (present_pacing_on() && last_submit_us
			           && (__atomic_load_n(&gnew, __ATOMIC_ACQUIRE) || __atomic_load_n(&new_frame, __ATOMIC_ACQUIRE)))
				pace_bypass++;   /* v90: overlay/dialog/intro bypassed the pacing hold */
			while (!__atomic_load_n(&gnew, __ATOMIC_ACQUIRE) && !__atomic_load_n(&new_frame, __ATOMIC_ACQUIRE) && now_us() - last_paced_us < period) SDL_DelayPrecise(250000);
			last_paced_us += period;   /* v43: phase-locked grid (was = now: phase wandered with acquire jitter) */
			if (now_us() - last_paced_us > period) last_paced_us = now_us();   /* fell behind: resync, no phase debt */
		}
		{	/* framegen: the blended frame is on screen; curr itself is due 16.7 ms after the blend's
			 * swapchain acquire. Wait for it here, stopping 1.5 ms early so a vsync acquire still
			 * blocks for the refresh itself (sleeping the whole way would miss it and cost a whole
			 * extra refresh); in mailbox/immediate the present lands ~1.5 ms early instead. A newer
			 * base frame, the menu opening, or framegen being switched off/blocked ends the wait at
			 * once: the new frame supersedes the pending original, the menu wants its present now,
			 * and switching off must not leave the blend as the final picture. Events wait with us,
			 * as they do in the vsync acquire. */
			if (window_framegen_requested() && !window_framegen_on()) {
				if (!fg_blocked_logged) { fg_blocked_logged = 1;
					fprintf(stderr, "    framegen: inactive (mult %d at base %d%s: valid pairs 30->45/60, 45->90, 60->120 saja)\n",
					        window_framegen_mult(), display_frame_rate(), display_native_fallback() ? ", movie fallback" : ""); }
			} else if (window_framegen_blocked()) {
				if (!fg_blocked_logged) { fg_blocked_logged = 1; fprintf(stderr, "    framegen: on but auto-disabled at render scale >= 2 (RECOMP_FRAMEGEN_BLOCK_2X=1)\n"); }
			} else fg_blocked_logged = 0;
			while (fg_pending_idx >= 0 && window_framegen_active() && !overlay_is_open() && !overlay_dialog_active()
			       && !__atomic_load_n(&gnew, __ATOMIC_ACQUIRE) && !__atomic_load_n(&new_frame, __ATOMIC_ACQUIRE)) {
				uint64_t now = now_us();
				if (now + 1500 >= fg_pending_due_us) break;
				uint64_t wait = fg_pending_due_us - 1500 - now;
				SDL_DelayPrecise((wait > 1000 ? 1000 : wait) * 1000);
			}
		}
		uint64_t t_blit0 = now_us();
		SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
		if (!cmd) {
			if (!command_error_logged) fprintf(stderr, "    window: GPU command buffer acquisition failed: %s\n", SDL_GetError());
			command_error_logged = 1;
			continue;
		}
		uint64_t t_blit1 = now_us();   /* the swapchain wait below is vsync, not a cost metrics.c should count */
		/* this loop's frame two submits back is finished before SDL's acquire below looks at its own
		 * in-flight fence (SDL allows two frames in flight: that fence is this frame's or an older one):
		 * a locked poll of this loop's own fence for it, then the sweep that retires it from SDL's
		 * submitted list -- in SDL 3.4.16 the acquire reads, waits on and releases that fence unlocked,
		 * racing every other thread's submit, and then blocks for vsync, so it can't run under the
		 * host's lock itself; see gpulock.h. The pacing is what it was: the acquire's wait finds the
		 * fence done and blocks only in nextDrawable, for vsync, as before. */
		static SDL_GPUFence *frame_fence[3]; static int frame_fi;
		{ int k = (frame_fi + 3 - frames_in_flight) % 3;   /* the submit SDL's acquire will look at: frames_in_flight back */
		  if (frame_fence[k]) { SDL_WaitForGPUFences(gpu, true, &frame_fence[k], 1); SDL_ReleaseGPUFence(gpu, frame_fence[k]); frame_fence[k] = 0; } }
		const uint64_t t_fence = now_us();   /* vc215-fix2 split: t_blit1->t_fence = fif fence wait (GPU behind?) */
		/* this loop's SDL_GPU calls under the renderer's lock (gfx_dispatch.c), with Vulkan: SDL's Vulkan backend (3.4.16) isn't
		 * safe against this thread recording and submitting while the renderer creates, records and submits on others. With
		 * GPU transfers and snapshots on (gfx_gpu.c), which make and copy more each frame, Killzone crashed inside SDL in this
		 * thread's submit, or jumped into garbage, in 3 of 4 windowed runs; under the lock, none in 7+ (2026-10-26). Mailbox
		 * RECOMP_WINDOW_LOCK=0|1 picks. The swapchain acquire runs outside it in every present mode (DECKPERF-01): mailbox
		 * was thought not to wait there, but a compositor may pace it anyway -- the suspect for Uncharted on a Steam Deck in
		 * Game Mode (gamescope): 5-15 fps, ~0.15 ms of render time a draw, the window loop at exactly 60, the CPU half idle,
		 * Desktop Mode much faster; an acquire that waits under the lock leaves the render thread only the gaps between
		 * refreshes (the performance log's acquire_ms and lock_wait_ms show it). The unlocked acquire is the vsync path's,
		 * safe the same way (the fence poll and sweep above). RECOMP_WINDOW_ACQUIRE_LOCKED=1: mailbox/immediate acquire under the lock, as
		 * before (the A/B) */
		extern void gfx_lock_enter(void), gfx_lock_leave(void);
		static int wlock = -1; if (wlock < 0) { const char *e = getenv("RECOMP_WINDOW_LOCK"), *dv = SDL_GetGPUDeviceDriver(gpu); wlock = e && *e ? *e != '0' : dv && !strcmp(dv, "vulkan"); }
		static int acq_locked = -1; if (acq_locked < 0) { const char *e = getenv("RECOMP_WINDOW_ACQUIRE_LOCKED"); acq_locked = e && *e && *e != '0'; }
		const int acq_unlock = wlock && !(self_paced && acq_locked);
		if (wlock) gfx_lock_enter();
		const uint64_t t_lock = now_us();   /* vc215-fix2: t_fence->t_lock = gfx_lock wait (aq batch holding it?) */
		gpu_sweep(gpu);
		const uint64_t t_sweep = now_us();
		if (acq_unlock) gfx_lock_leave();   /* (the acquire may wait a refresh: outside the lock) */
		SDL_GPUTexture *swap = 0;
		uint32_t ww = 0, wh = 0;
		int got_swap = SDL_WaitAndAcquireGPUSwapchainTexture(cmd, win, &swap, &ww, &wh);
		if (!got_swap && !acquire_error_logged) {
			fprintf(stderr, "    window: GPU swapchain texture acquisition failed: %s\n", SDL_GetError());
			acquire_error_logged = 1;
		}
		uint64_t t_blit2 = now_us();
		metrics_add_window_acquire(t_blit2 - t_blit1);   /* (the performance log's acquire_ms: what the swapchain made this loop wait) */
		if (acq_unlock) gfx_lock_enter();
		/* vc215-fix2: relock wait is inside present_ms, not acquire_ms; split all five segments */
		acq_split_add(&acq_split, t_fence - t_blit1, wlock ? t_lock - t_fence : 0,
		              t_sweep - t_lock, t_blit2 - t_sweep, acq_unlock ? now_us() - t_blit2 : 0);
		if (got_swap && ww && wh) { win_pw = ww; win_ph = wh; }
		/* the frame to show, picked after the drawable wait: whatever the game flipped while this loop
		 * waited for vsync goes out now, not a refresh later */
		pthread_mutex_lock(&lock);
		int have_frame = new_frame;
		uint32_t pw = fw, ph = fh;
		SDL_GPUTransferBuffer *up_xfer = 0;
		int fg_new_base = 0, fg_curr_idx = -1;   /* framegen: this present consumes a new GPU frame, from this gtex slot */
		if (gnew) { gshow = gidx; gnew = 0; fg_new_base = 1; fg_curr_idx = gidx;
			if (gseq_shown && gseq > gseq_shown + 1) g_dropped += gseq - gseq_shown - 1;
			gseq_shown = gseq;
		} else if (gshow >= 0) g_repeat++;
		{ static uint64_t last_drop_log; const uint64_t nw = now_us();   /* v84: unconditional 5 s tick + submit-interval stats (fast = mailbox-replace risk) */
		  if (nw - last_drop_log > 5000000) { last_drop_log = nw;
			fprintf(stderr, "    window: present seq %llu dropped %llu repeat %llu submits %llu fast-submits %llu min-interval %.2f ms pacing %d\n",
			        (unsigned long long)gseq, (unsigned long long)g_dropped, (unsigned long long)g_repeat,
			        (unsigned long long)stat_submits, (unsigned long long)stat_fast_submits,
			        stat_min_interval_us ? stat_min_interval_us / 1000.0 : -1.0, present_pacing_on());
			/* v90 pacing evidence: config stamp + interval histogram + risk +
			 * dropped/repeat deltas + pacing wait/bypass + shown-frame age.
			 * Correlate with perf pass_ms/render_ms on the same seconds: at 1x
			 * Native 60 the GPU was 78% busy yet dropped rose ~341 with fast 0
			 * (mailbox supersede from uneven guest/CPU submission, not GPU). */
			{ double as[5]; acq_split_avg_ms(&acq_split, as);   /* vc215-fix2: fence=GPU behind, lock/relock=aq lock, swap=compositor */
			  fprintf(stderr, "    acqsplit: fence %.2f lock %.2f sweep %.2f swap %.2f relock %.2f ms/present (n %llu)\n",
			          as[0], as[1], as[2], as[3], as[4], (unsigned long long)acq_split.n);
			  memset(&acq_split, 0, sizeof acq_split); }
			fprintf(stderr, "    pacing v95: panel %.1f Hz mode %s fif %d margin %lld us pacing %d base %d fg %d->%d | iv<4 %llu 4-8 %llu 8-12 %llu 12-16 %llu 16-20 %llu 20-25 %llu 25-33 %llu 33-50 %llu 50+ %llu risk<period %llu | dropped+%llu repeat+%llu | waits %llu avg %.2f max %.2f ms bypass %llu | age avg %.2f max %.2f ms stale %llu jit %llu | grid %d resync+%llu\n",
			        panel_refresh_hz(), present_mode_v, frames_in_flight, (long long)present_margin_us(), present_pacing_on(),
			        display_frame_rate(), window_framegen_mult(), window_framegen_active() ? window_framegen_target() : 0,
			        (unsigned long long)pace_hist[0], (unsigned long long)pace_hist[1], (unsigned long long)pace_hist[2],
			        (unsigned long long)pace_hist[3], (unsigned long long)pace_hist[4], (unsigned long long)pace_hist[5],
			        (unsigned long long)pace_hist[6], (unsigned long long)pace_hist[7], (unsigned long long)pace_hist[8],
			        (unsigned long long)pace_risk,
			        (unsigned long long)(g_dropped - pace_last_dropped), (unsigned long long)(g_repeat - pace_last_repeat),
			        (unsigned long long)pace_waits, pace_waits ? pace_wait_us / 1000.0 / (double)pace_waits : 0.0,
			        pace_wait_max_us / 1000.0, (unsigned long long)pace_bypass,
			        pace_age_n ? pace_age_sum_us / 1000.0 / (double)pace_age_n : -1.0, pace_age_max_us / 1000.0,
			        (unsigned long long)pace_age_stale, (unsigned long long)pace_age_jit,
			        present_grid_on(), (unsigned long long)(present_grid.resyncs - pace_last_resyncs));
			stat_submits = stat_fast_submits = stat_min_interval_us = 0;
			memset(pace_hist, 0, sizeof pace_hist); pace_risk = pace_waits = pace_wait_us = pace_wait_max_us = pace_bypass = 0;
			pace_age_n = pace_age_sum_us = pace_age_max_us = pace_age_stale = pace_age_jit = 0;
			pace_last_dropped = g_dropped; pace_last_repeat = g_repeat; pace_last_resyncs = present_grid.resyncs; } }
		shown_slot = gshow >= 0 ? gshow : -2;   /* v80: touch/re-present follow the shown frame's tag */
		SDL_GPUTexture *gsrc = gshow >= 0 ? gtex[gshow] : 0; uint32_t gw = gshow >= 0 ? gtw[gshow] : 0, gh = gshow >= 0 ? gth[gshow] : 0, gl = gshow >= 0 ? gtl[gshow] : 1;
		if (have_frame && gpu && ensure_src_texture(pw, ph)) {
			void *dst = SDL_MapGPUTransferBuffer(gpu, xfer, true);
			/* the overlay goes on AFTER the game frame, into this upload copy -- never into
			 * `frame` itself (the software path's next guest-memory read overwrites it fresh
			 * anyway) and nowhere near guest memory, so RECOMP_SHOT (read straight from guest
			 * memory, elsewhere) never sees it */
			if (dst) { memcpy(dst, frame, 4 * pw * ph); if (!(overlay_draws_hud() && !osd_cpu())) metrics_osd_composite((uint8_t *)dst, pw, pw, ph); SDL_UnmapGPUTransferBuffer(gpu, xfer); up_xfer = xfer; }   /* (the ImGui HUD draws the overlay below otherwise) */
			new_frame = 0;
		}
		pthread_mutex_unlock(&lock);
		if (up_xfer) {
			SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
			SDL_GPUTextureTransferInfo src = { .transfer_buffer = up_xfer, .pixels_per_row = pw, .rows_per_layer = ph };
			SDL_GPUTextureRegion dst = { .texture = src_tex, .w = pw, .h = ph, .d = 1 };
			SDL_UploadToGPUTexture(cp, &src, &dst, true);
			SDL_EndGPUCopyPass(cp);
		}
		const int has_picture = got_swap && swap && (gsrc || src_tex);
		int fg_blend_done = 0;   /* framegen: this present was the blend (set inside has_picture, read after the submit) */
		if (has_picture) {
			/* the 960x544-aspect frame inside the (resizable) window, in whichever aspect mode the
			 * overlay's Display page picked (present_rect, above: fit/stretch/fill) */
			uint32_t sw = gsrc ? gw : stw, sh = gsrc ? gh : sth;
			float px, py, pw2, ph2, dx, dy, dw, dh;
			const float frame_k = gsrc && gshow >= 0 ? slot_k[gshow] : cpu_k;         /* v80: this frame's own k */
			const int frame_movie = gsrc && gshow >= 0 ? slot_movie[gshow] : cpu_movie;
			present_rect_ex((float)ww, (float)wh, (float)sw, (float)sh, frame_k, frame_movie, &px, &py, &pw2, &ph2, &dx, &dy, &dw, &dh);
			{	/* Senran v36: one line when the present rect changes (16:9 centring proof) */
				static float lww, lwh, lsw, lsh, ldx, ldw, ldh, lk; static int lmode = -1, lmovie = -1;
				const float k = frame_k;
				if (ww != lww || wh != lwh || sw != lsw || sh != lsh || dx != ldx || dw != ldw || dh != ldh || k != lk || aspect_mode != lmode || frame_movie != lmovie) {
					fprintf(stderr, "    window: present rect ww %u wh %u sw %u sh %u dx %.1f dy %.1f dw %.1f dh %.1f k %.4f aspect %s movie %d\n",
					        ww, wh, sw, sh, dx, dy, dw, dh, k, aspect_name(frame_movie ? ASPECT_FIT : aspect_mode), frame_movie);
					lww = ww; lwh = wh; lsw = sw; lsh = sh; ldx = dx; ldw = dw; ldh = dh; lk = k; lmode = aspect_mode; lmovie = frame_movie;
				}
			}
			/* a frame with mip levels (window_present_gpu): the smallest level still at least the size it is
			 * drawn at, so the last linear step shrinks by under 2x */
			uint32_t lv = 0;
			if (gsrc) while (lv + 1 < gl && ph2 / (float)(2u << lv) >= dh && pw2 / (float)(2u << lv) >= dw) lv++;
			/* framegen's blend, when this is a new GPU frame ~33 ms after the previous shown one
			 * (25-40 ms flip-to-flip), same size, menu closed: present prev+curr mixed now and owe
			 * curr its own present in 16.7 ms (the state update after the submit). prev's slot is
			 * safe to sample: the producer skips gshow, which was prev until the pick above, and
			 * this recording runs under the renderer's lock as the plain present does. */
			int fg_blend = 0, fg_blend_prev = fg_prev_idx; float fg_blend_alpha = 0.5f;
			if (!fg_new_base && fg_pending_kind == 2 && gsrc && gshow == fg_pending_idx
			    && fg_pending_prev_idx >= 0 && gtex[fg_pending_prev_idx]
			    && gtw[fg_pending_prev_idx] == gw && gth[fg_pending_prev_idx] == gh
			    && !overlay_is_open() && !overlay_dialog_active() && window_framegen_active()) {
				/* v90 1.5x held blend due: blend(prev,A,2/3); A stays prev for phase 1 */
				fg_blend = 1; fg_blend_prev = fg_pending_prev_idx; fg_blend_alpha = fg_pending_alpha;
			} else if (fg_new_base && gsrc && fg_prev_idx >= 0 && fg_prev_idx != fg_curr_idx && gtex[fg_prev_idx]
			    && gtw[fg_prev_idx] == gw && gth[fg_prev_idx] == gh
			    && slot_movie[fg_prev_idx] == slot_movie[fg_curr_idx]
			    && fabsf(slot_k[fg_prev_idx] - slot_k[fg_curr_idx]) < 0.001f   /* v80: never blend across a movie<->Hor+ transition */
			    && !overlay_is_open() && !overlay_dialog_active() && window_framegen_active()
			    && fg_gate(gready_us[fg_curr_idx] - fg_prev_ready_us, display_frame_rate())) {
				if (window_framegen_mult() == 200) fg_blend = 1;                    /* alpha 0.5, owe original */
				else if (fg_phase == 1) { fg_blend = 1; fg_blend_alpha = 1.0f / 3.0f; }   /* 1.5x phase 1 */
				/* 1.5x phase 0 reaching here was not held (overlay/gate at peek): plain, resync */
			}
			/* the overlay, if open, on top of the frame just blitted -- after it, on the same
			 * swapchain texture, for both the GPU-presented path (gsrc) and the software path
			 * (src_tex): see overlay_frame's own comment on why LOAD, not CLEAR */
			double dt = last_overlay_t ? (double)(t_blit0 - last_overlay_t) / 1e6 : 1.0 / 60.0;
			last_overlay_t = t_blit0;
			/* the free pointer as a touch cursor -- Alt / Option held, or a click under way -- over the picture: the
			 * bumper cursor's ring in its place (the OS arrow hidden, overlay_touch_cursor), blue on the front panel,
			 * orange on the rear (the right button), filled while pressed; over the bars or a menu, the arrow */
			int mt = 0, mtx = 0, mty = 0;
			if (!rel_on && !overlay_is_open() && !overlay_mouse_captured() && ((SDL_GetModState() & SDL_KMOD_ALT) || touch_down || mouse_rear_down)) {
				float px, py; SDL_GetMouseState(&px, &py);
				mt = mouse_to_touch(px, py, 0, &mtx, &mty);
			}
			overlay_touch_cursor(mt);
			/* the gamepad-touch markers: the bumper cursor, the touchpad's fingers, a right-button rear
			 * touch; the rear panel's rows outlined while rear touch is in play */
			OverlayMark mk[TP_FINGERS + ST_FINGERS + 6]; int nm = 0; float rear[4] = {0, 0, 0, 0};
			if (flick_down) { touch_to_point(flick_x, flick_y, &mk[nm].x, &mk[nm].y); mk[nm].rear = 0; mk[nm].pressed = 1; mk[nm].cursor = 0; nm++; }
			if (twist_down) for (int i = 0; i < 2; i++) { touch_to_point(twist_x[i], twist_y[i], &mk[nm].x, &mk[nm].y); mk[nm].rear = 0; mk[nm].pressed = 1; mk[nm].cursor = 0; nm++; }
			if (cur_mode) { touch_to_point(cur_x[cur_mode - 1], cur_y[cur_mode - 1], &mk[nm].x, &mk[nm].y); mk[nm].rear = cur_mode == 2; mk[nm].pressed = cur_down; mk[nm].cursor = 1; nm++; }
			if (cur_mode && cur2_on) { touch_to_point(cur2_x[cur_mode - 1], cur2_y[cur_mode - 1], &mk[nm].x, &mk[nm].y); mk[nm].rear = cur_mode == 2; mk[nm].pressed = cur_down; mk[nm].cursor = 1; nm++; }
			for (int i = 0; i < TP_FINGERS; i++) if (tp_down[i]) { touch_to_point(tp_x[i], tp_y[i], &mk[nm].x, &mk[nm].y); mk[nm].rear = tp_port[i]; mk[nm].pressed = 1; mk[nm].cursor = 0; nm++; }
			for (int i = 0; i < ST_FINGERS; i++) if (st_down[i] && st_port[i]) { touch_to_point(st_x[i], st_y[i], &mk[nm].x, &mk[nm].y); mk[nm].rear = 1; mk[nm].pressed = 1; mk[nm].cursor = 0; nm++; }   /* (a rear touch from the screen: the finger isn't where it lands) */
			if (mt) { touch_to_point(mtx, mouse_rear_down ? clampi(mty, REAR_Y0, REAR_Y1) : mty, &mk[nm].x, &mk[nm].y); mk[nm].rear = mouse_rear_down; mk[nm].pressed = touch_down || mouse_rear_down; mk[nm].cursor = 1; nm++; }
			else if (mouse_rear_down) { touch_to_point(mouse_rear_x, mouse_rear_y, &mk[nm].x, &mk[nm].y); mk[nm].rear = 1; mk[nm].pressed = 1; mk[nm].cursor = 0; nm++; }
			int rear_in_play = cur_mode == 2 || rb_held || mouse_rear_down;
			for (int i = 0; i < TP_FINGERS; i++) rear_in_play |= tp_down[i] && tp_port[i];
			for (int i = 0; i < ST_FINGERS; i++) rear_in_play |= st_down[i] && st_port[i];
			if (rear_in_play) { float x0, y0, x1, y1; touch_to_point(0, REAR_Y0, &x0, &y0); touch_to_point(1920, REAR_Y1 + 1, &x1, &y1); rear[0] = x0; rear[1] = y0; rear[2] = x1 - x0; rear[3] = y1 - y0; }
			static int ov_fuse_env = -1; if (ov_fuse_env < 0) { const char *e = getenv("RECOMP_OVERLAY_FUSE"); ov_fuse_env = !e || *e != '0'; }
			const int ov_fuse = ov_fuse_env;
			extern void post_set_overlay_cb(void (*)(SDL_GPUCommandBuffer *, SDL_GPURenderPass *));
			extern int post_overlay_was_consumed(void);
			if (ov_fuse) { overlay_prepare(cmd, ww, wh, dt, mk, nm, rear); post_set_overlay_cb(overlay_draw_prepared); }
			/* FXAA and sharpening (post.c), or else the plain scaled blit */
			extern int post_present_ex(SDL_GPUDevice *, SDL_GPUCommandBuffer *, SDL_GPUTexture *, uint32_t, uint32_t, uint32_t, float, float, float, float, SDL_GPUTexture *, SDL_GPUTextureFormat, float, float, float, float, int, uint32_t, uint32_t, uint64_t);   /* v42: frame capture time = represent-cache key */
			extern int post_present_blend_ex(SDL_GPUDevice *, SDL_GPUCommandBuffer *, SDL_GPUTexture *, SDL_GPUTexture *, uint32_t, uint32_t, uint32_t, float, float, float, float, SDL_GPUTexture *, SDL_GPUTextureFormat, float, float, float, float, int, uint32_t, uint32_t, float);
			int fg_done = 0;
			if (fg_blend) {
				uint64_t bt0 = now_us();
				fg_done = post_present_blend_ex(gpu, cmd, gtex[fg_blend_prev], gsrc, gw, gh, gl, px, py, pw2, ph2, swap, SDL_GetGPUSwapchainTextureFormat(gpu, win), dx, dy, dw, dh, gfused[fg_blend_prev] && gfused[gshow], ww, wh, fg_blend_alpha);
				float ms = (float)(now_us() - bt0) / 1000.0f;
				fg_blend_ms_v = fg_blend_ms_v > 0 ? fg_blend_ms_v + (ms - fg_blend_ms_v) * 0.1f : ms;
				if (!fg_done) fg_blend = 0;   /* blend unavailable: curr plainly, no pending original */
				fg_blend_done = fg_blend;
			}
			if (!fg_done && !post_present_ex(gpu, cmd, gsrc ? gsrc : src_tex, sw, sh, gsrc ? gl : 1, px, py, pw2, ph2, swap, SDL_GetGPUSwapchainTextureFormat(gpu, win), dx, dy, dw, dh, gsrc && gshow >= 0 ? gfused[gshow] : 0, ww, wh, gsrc && gshow >= 0 ? gready_us[gshow] : 0)) {
				SDL_GPUBlitInfo blit = {
					.source = { .texture = gsrc ? gsrc : src_tex, .mip_level = lv, .x = (Uint32)px >> lv, .y = (Uint32)py >> lv, .w = (Uint32)pw2 >> lv, .h = (Uint32)ph2 >> lv },
					.destination = { .texture = swap, .x = (Uint32)dx, .y = (Uint32)dy, .w = (Uint32)dw, .h = (Uint32)dh },
					.load_op = SDL_GPU_LOADOP_CLEAR, .clear_color = { 0, 0, 0, 1 }, .filter = SDL_GPU_FILTER_LINEAR,
				};
				SDL_BlitGPUTexture(cmd, &blit);
			}
			if (ov_fuse) { if (!post_overlay_was_consumed()) overlay_draw_prepared_pass(cmd, swap); post_set_overlay_cb(0); }
			else { overlay_frame(cmd, swap, ww, wh, dt); overlay_marks(cmd, swap, ww, wh, dt, mk, nm, rear); }
		}
		SDL_GPUFence *submitted = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
		frame_fence[frame_fi] = submitted; frame_fi = (frame_fi + 1) % 3;   /* vsync via the swapchain paces this loop; the fence is for the poll above, frames_in_flight on */
		/* Senran v11: RECOMP_GPU_FENCE_STATS window mark -- an empty fenced command buffer
		 * right behind this submit (still under the gfx lock), so the post FXAA/CAS +
		 * overlay segment is measured apart from the game's scenes (gfx_gpu.c) */
		if (submitted && has_picture) { extern void gfx_gpu_fence_window_mark(void); gfx_gpu_fence_window_mark(); }
		if (!submitted && !submit_error_logged) {
			fprintf(stderr, "    window: GPU frame submission failed: %s\n", SDL_GetError());
			submit_error_logged = 1;
		} else if (submitted && !first_frame_submitted && has_picture) {
			fprintf(stderr, "    window: first frame submitted to GPU swapchain (%ux%u, %s source)\n",
			        ww, wh, gsrc ? "GPU" : "CPU");
			startup_milestone("frame-pertama-submit");
			first_frame_submitted = 1;
		}
		if (wlock) gfx_lock_leave();
		uint64_t t_blit3 = now_us();
		if (has_picture && submitted) {   /* v84 pacing/evidence + v90 histogram/risk/age */
			const uint64_t per = (uint64_t)(1e6 / panel_refresh_hz());
			if (last_submit_us) { const uint64_t iv = t_blit3 - last_submit_us;
				if (!stat_min_interval_us || iv < stat_min_interval_us) stat_min_interval_us = iv;
				if (iv < per * 4 / 5) stat_fast_submits++;
				static const uint64_t edges[8] = { 4000, 8000, 12000, 16000, 20000, 25000, 33000, 50000 };
				int b = 0; while (b < 8 && iv >= edges[b]) b++; pace_hist[b]++;
				if (iv < per) pace_risk++; }
			if (fg_new_base && gsrc && gshow >= 0 && gready_us[gshow] && t_blit3 >= gready_us[gshow]) {
				const uint64_t age = t_blit3 - gready_us[gshow];   /* flip -> submit: stale vs just-in-time */
				pace_age_n++; pace_age_sum_us += age; if (age > pace_age_max_us) pace_age_max_us = age;
				if (age > per) pace_age_stale++; if (age < 2000) pace_age_jit++;
			}
			stat_submits++; last_submit_us = t_blit3;
			if (present_grid_on()) present_grid_submitted(&present_grid, (int64_t)t_blit3, present_margin_us());
		}
		{	/* each newly shown GPU frame: the flip -> submit time, plus the compositor and scan-out estimate,
			 * into the automatic A/V sync's picture term (av_video_ms); RECOMP_LATENCY_LOG=1 prints the
			 * terms once a second */
			static int on = -1; if (on < 0) on = getenv("RECOMP_LATENCY_LOG") != 0;
			static int last_shown = -1; static uint64_t sum, n, mx, t_rep; static float refresh_ms = 16.7f; static uint64_t t_mode;
			if (t_blit3 - t_mode > 2000000) {   /* the display's refresh, re-read now and then (the window may move) */
				const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
				if (dm && dm->refresh_rate > 1) refresh_ms = 1000.0f / dm->refresh_rate;
				t_mode = t_blit3;
			}
			if (gsrc && gshow >= 0 && gshow != last_shown && gready_us[gshow]) {
				uint64_t d = t_blit3 - gready_us[gshow];
				if (d < 200000) av_video_ms += ((float)d / 1e3f + 1.5f * refresh_ms - av_video_ms) * 0.05f;
				sum += d; n++; if (d > mx) mx = d;
				if (on && t_blit3 - t_rep > 1000000) {
					extern float display_frame_period_ms(void);
					fprintf(stderr, "    latency: flip -> submit avg %.1f ms max %.1f ms over %llu frames (frames in flight %d); A/V: flip interval %.1f + after flip %.1f (refresh %.1f) - audio %.1f/%.1f -> delay %d/%d ms\n",
					        sum / 1e3 / (double)n, mx / 1e3, (unsigned long long)n, frames_in_flight, display_frame_period_ms(), av_video_ms, refresh_ms, av_audio_ms[0], av_audio_ms[1], av_applied[0], av_applied[1]);
					sum = n = mx = 0; t_rep = t_blit3;
				}
			}
			last_shown = gshow;
		}
		{	/* framegen bookkeeping, once the present is submitted: base/output fps EMAs, the pending
		 * present's due time, prev/phase for the next blend, and a 1 Hz log while active. A present
		 * that didn't happen (no swapchain, submit failed) changes nothing: the next interval then
		 * falls outside the gate and framegen falls back on its own. */
			if (has_picture && submitted) {
				if (fg_new_base && gsrc) fg_note_base(gready_us[fg_curr_idx]);
				if (window_framegen_active() && (fg_blend_done || fg_new_base || fg_pending_idx >= 0)) {
					if (fg_last_out_us && t_blit3 > fg_last_out_us) {
						uint64_t interval = t_blit3 - fg_last_out_us;
						if (interval >= 4000 && interval <= 200000) {
							float fps = 1000000.0f / (float)interval;
							fg_out_fps_v = fg_out_fps_v > 0 ? fg_out_fps_v + (fps - fg_out_fps_v) * 0.1f : fps;
						}
					}
					fg_last_out_us = t_blit3;
				}
				const int mult = window_framegen_mult(), base = display_frame_rate();
				if (fg_blend_done && fg_pending_kind == 2 && !fg_new_base) {
					/* held 1.5x blend shown; nothing owed until phase 1's frame */
					fg_last_blend_us = t_blit3; fg_blends_since_log++;
					fg_clear_pending();
				} else if (fg_blend_done) {
					fg_last_blend_us = t_blit3; fg_blends_since_log++;
					fg_pending_idx = fg_curr_idx; fg_pending_kind = 1; fg_pending_prev_idx = -1; fg_pin0 = fg_pin1 = -1;
					if (mult == 150) {   /* phase 1: orig due 22.2 ms after its flip (even slots) */
						fg_pending_due_us = gready_us[fg_curr_idx] + fg_out_period_us(base, mult);
						fg_phase = 0;
					} else               /* 2x: orig one output period after the blend's acquire */
						fg_pending_due_us = t_blit2 + fg_out_period_us(base, mult);
					if (fg_pending_due_us < t_blit3 + 4000) fg_pending_due_us = t_blit3 + 4000;
				} else if (fg_new_base || fg_pending_idx == gshow) {
					if (fg_pending_kind == 2 && fg_new_base) fg_dropped_pending++;   /* held blend superseded */
					fg_clear_pending();   /* a new base supersedes the owed present; this present was it */
				}
				if (fg_new_base && gsrc) {
					/* this frame is the next blend's prev -- unless the menu is up, so closing it
					 * doesn't blend across the pause (the first frame after is plain, then blends resume).
					 * A plain (unblended) new base resyncs the 1.5x phase to 0. */
					fg_prev_idx = (overlay_is_open() || overlay_dialog_active()) ? -1 : fg_curr_idx;
					fg_prev_ready_us = gready_us[fg_curr_idx];
					if (!fg_blend_done) fg_phase = 0;
				} else if (has_picture && !gsrc) { fg_prev_idx = -1; fg_clear_pending(); fg_phase = 0; }   /* the CPU path has no prev texture */
				if (window_framegen_active() && fg_blends_since_log && t_blit3 - fg_last_log_us >= 1000000) {
					fg_last_log_us = t_blit3;
					fprintf(stderr, "    framegen: %d->%d submitted (panel %.1f Hz caps display), base %.1f fps, output %.1f fps, blend %.2f ms (CPU record), %u blends/s, dropped-pending %llu%s\n",
					        base, window_framegen_target(), panel_refresh_hz(), fg_base_fps_v, fg_out_fps_v, fg_blend_ms_v,
					        fg_blends_since_log, (unsigned long long)fg_dropped_pending,
					        t_blit3 - fg_last_blend_us < 200000 ? "" : " (idle: interval/menu/scale)");
					fg_blends_since_log = 0;
				}
			}
		}
		metrics_window_frame((t_blit1 - t_blit0) + (t_blit3 - t_blit2));   /* upload + blit/submit; (t_blit2 - t_blit1) is the vsync wait, excluded */

		char title[160];
		if (metrics_title(title, sizeof title)) SDL_SetWindowTitle(win, title);
	}
}

/* (GAME-LANG) the host's preferred locale for apputil.c's system language (game_lang "auto"): SDL's first one;
 * 0 when SDL knows none. Needs no initialised SDL subsystem. */
int window_host_locale(char *lang, int nl, char *country, int nc) {
	int n = 0; SDL_Locale **l = SDL_GetPreferredLocales(&n);
	int ok = l && n > 0 && l[0] && l[0]->language;
	if (ok) { snprintf(lang, (size_t)nl, "%s", l[0]->language); snprintf(country, (size_t)nc, "%s", l[0]->country ? l[0]->country : ""); }
	SDL_free(l);
	return ok;
}
