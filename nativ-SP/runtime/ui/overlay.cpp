/*
 * The in-game overlay: the one C++ translation unit in this project, so Dear ImGui
 * (third_party/imgui/) stays out of every other file. overlay.h is the plain-C contract the rest of
 * the host (window.c, mainly) calls through; this file never reaches back into window.c's own
 * statics -- it calls the small getters/setters window.c, gfx_gpu.c, metrics.c and settings.c each
 * expose for it, declared locally below, the same way every other file in this project declares an
 * `extern` for a function it needs instead of sharing a header (see e.g. window.c's own use of
 * gfx_gpu_render_scale_cycle).
 *
 * Two states, one ImGui frame per present (window.c's present loop calls overlay_frame, then
 * overlay_marks; exactly one of them builds, keyed on overlay_is_open()):
 *   - the full menu (build_ui; F10, Escape, Back+Start or Guide in window.c): a tabbed window with
 *     every setting, the controls reference and the help page. The game is paused while it's up
 *     (display.c), every event is ImGui's (window.c), keyboard and gamepad navigation are on.
 *   - closed (build_closed): the HUD -- the performance overlay's lines and the gamepad-touch
 *     markers -- plus the MENU BAR (since BAR-NOHOVER 2026-11-13 never brought down by the pointer or a pull tab:
 *     only the headless dump shows it; the player's menu is the full one, F10 / Select + Start / PS) -- a strip that slid down from the window's top edge when the
 *     pointer rests within a few pixels of it (or the pull tab at the top centre is tapped: touch
 *     has no hover), stays while the pointer is over it or one of its menus is open, and slides
 *     away about a second after the pointer leaves. The game keeps running under it; only the full
 *     menu (which the bar's reference pages open) pauses. Its menus edit the same settings the
 *     full menu's pages do, through the same setters, and every item with a hotkey shows it, so
 *     the bar teaches the keys. Pointer-only by design (no keyboard/gamepad navigation while
 *     closed: a game's keys and pad are never ImGui's then); window.c asks overlay_mouse_captured()
 *     before it turns a mouse event into a touch, so a click or drag on the bar never reaches the
 *     game. Also here: a one-time hint toast (settings key menu_hint_shown), Game > Pause without
 *     the menu, and the OS cursor hidden after a few seconds still over the picture.
 *   - the shader prep card (build_prep): a start whose shader warm-up would take more than a few seconds (gfx_gpu.c's
 *     shader prep: a first start, an update's new recipes, a cleared OS cache) pauses the game under it with the
 *     progress and Skip; it closes by itself when the builds are done. Skipped (or closed any way: Escape, F10, the
 *     quit card's Keep playing), the builds go on behind the game with a line in the corner until they're done.
 *   - the touch card (build_intro): the first game a player starts shows it over the game, paused as Game > Pause
 *     pauses it, so input keeps its in-game path (the hidden, captured mouse, Alt's touch pointer, a bumper's
 *     crosshair, the touchpad's marks): how to touch the Vita's screen with a keyboard and mouse, a controller or a
 *     touch screen, the device in use highlighted; done by a real touch on either panel (window_touch_contacts), or
 *     skipped with Escape or F10. Once per player: shared settings key touch_intro_shown.
 *   - the quit card (build_quit): a request to close the game window (Cmd+W, Cmd+Q, the close button, Alt+F4) opens it
 *     first, the game paused: Keep playing, or Quit; a second request while it's up quits (window.c).
 *   - headless, one-shot (overlay_render_forced, RECOMP_OVERLAY_DUMP: window.c's own comment) --
 *     never touches overlay_is_open()/open/close, so it can never leave the real pause/input/audio
 *     state the rest of the host keys off that open flag for stuck on. No platform backend (no
 *     window to attach one to): the caller's own w/h stand in for a display size, there is no
 *     pointer, and RECOMP_OVERLAY_DUMP_UI picks what to force on screen (see overlay.h).
 */
#include "imgui.h"
#include "kb_bind.h"   /* (KB-MAP) KB_PS */
#include "pad_bind.h"   /* (PAD-MAP) PAD_TRIGGER_* */
#include "pad_rows.h"   /* (MAP-UI) the controller buttons by the pad's own names */
#include "imgui_internal.h"   /* ClosePopupsExceptModals (Escape with a bar menu open: overlay_bar_dismiss below); ImFontAtlasTextureBlockConvert (prompts_load) */
#include "backends/imgui_impl_sdl3.h"
#include "backends/imgui_impl_sdlgpu3.h"
#include "gpulock.h"   /* the SDL submit below is the locked one, and ImGui's own submits run under the same lock (render_frame): Homebrew SDL 3.4.16's Metal fence race, see that header */
#include "overlay.h"
#include "ui_text.h"
#include "savedlg_ui.h"
#include "imedlg_ui.h"
#include "imedlg.h"
#include "savedlg.h"
#include "ui_theme.h"
#include "setting_defaults.h"   /* (U7) the shared defaults for the rows' "default" marks */
#include "frame_rates.h"        /* the allowed rates the frame-rate rows offer */
#include "ui_scale.h"
#include "pad_family.h"   /* (UI-01e) the pad's own button names, shared with the launcher */
#include "touch_controls.h"   /* (UI-01n) the on-screen buttons' layout, shared with window.c */
#include "menu_shell.h"   /* (UI-03) the sections as tabs across the top, one pad flow (menu_walk_test) */
#include "menu_hint.h"   /* (UI-02a) the start hint, per device */
#include "intro_skip.h"   /* (INTRO-01) the touch card ends by itself */
#include "device_pick.h"   /* (UI-02b) the chosen controller / camera, "not connected" */
#include <string>
#include <algorithm>
#include <vector>
#include "sysinfo.h"   /* the "Copy system info" text (U5) */
#define STBI_NO_STDIO
#include "third_party/stb/stb_image.h"   /* (its implementation: runtime/media/jpeg.c) */
#include "prompts_png.h"                 /* third_party/kenney-prompts/prompts.png as bytes (runtime/build.py writes it) */
#include "touch_icons_png.h"             /* v86: ui/touch_icons.png as bytes (runtime/build.py writes it; ui/make_touch_icons.py makes the PNG from Nelliel's reference sheet) */
#include "touch_icons_gray_png.h"
#include "settings_skin_png.h"             /* v109: ui/settings_skin.png (make_settings_skin.py from Nelliel's texture sheet + logo) */        /* v87: ui/touch_icons_gray.png as bytes (make_touch_icons_gray.py, Nelliel's grey-circle sheets) */
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>   /* v117 MODS read-only list */
#include <sys/stat.h>
#include <strings.h>
#include <ctype.h>
#include <mutex>
#include "freebattle.h"   /* Free Battle in-game: Game > FREE BATTLE panel (port FreeBattleStore.java) */
#include "freebattle_session.h"   /* v175 session/pending-OFF state */
#include "fb_avatar.h"
#include "mods_classify.h"   /* v185 hierarki MODS Umum/Karakter/Kostum/Lainnya */    /* avatar daftar karakter Free Battle dari Ui/chr_icon.cat data impor pengguna (runtime, tanpa aset dibundel) */
extern "C" int repatch_net_lobby_seq(void);   /* repatch.h: Ui/net_lobby.cat reads (Wireless Local) */
static void menu_touch_scroll(ImGuiWindow *const *hits, ImGuiWindow *const *tgts, int nwins);   /* v148: combo popup drag-scroll */

extern "C" {
#include "online/m2.h"   /* (online_status: the Game page's Online now) */
int net_online(void); const char *net_online_needs(void);
/* display.c */
void display_set_paused(int on);
/* window.c */
int window_get_aspect(void); void window_set_aspect(int mode);
int window_get_fullscreen(void); void window_set_fullscreen(int on); void window_set_size(int mult);
int window_raw_look(void); void window_set_raw_look(int on);
int window_controls_count(void);
int window_gyro_present(void);
void motion_recenter(void);
void window_controls_row(int i, const char **action, const char **key, const char **pad);
/* gfx_gpu.c: the GPU backend's internal resolution (1-gfx_gpu_render_scale_max) and F2's own cycle */
int gfx_gpu_render_scale(void); int gfx_gpu_render_scale_wanted(void); void gfx_gpu_render_scale_request(int n); void gfx_gpu_render_scale_cycle(void); int gfx_gpu_render_scale_max(void);
int gfx_gpu_hud_supported(void);   /* the game names its HUD draws (RECOMP_HUD_DRAWS): the HUD row applies */
int gfx_gpu_ssao_supported(void);   /* the game names its main 3D scene (RECOMP_SSAO): the ambient occlusion rows apply */
int gfx_gpu_fsr_supported(void);   /* the game's pack verified FSR 3.1 (RECOMP_FSR_SUPPORTED): the anti-aliasing row offers it */
int gfx_gpu_target_scale_supported(void);   /* the game names buffers it draws below the screen's resolution (RECOMP_TARGET_SCALE) */
int gfx_gpu_shader_prep(int *done, int *total, double *eta_s); void gfx_gpu_shader_prep_skip(void);   /* the shader prep card's state (build_prep) */
int display_pstv_looked(void);   /* display.c: the game asked for a PS TV's pad (the controller layout row applies) */
/* window.c: the swapchain's size in pixels (0 x 0 before the first frame); wider aspect support */
void window_pixel_size(uint32_t *w, uint32_t *h);
int window_aspect_supported(void);
float window_aspect_widen(void);
/* metrics.c: the F1 overlay's level, direct (not just cycling) and F1's cycle, and the live fps for the Performance page */
int metrics_osd_level(void); void metrics_osd_set(int level); void metrics_osd_cycle(void);
double metrics_fps(void);
int metrics_osd_lines(char (*out)[40], int max);   /* the F1 overlay's text, drawn here as the HUD (overlay_marks) */
int metrics_frame_times(float *ms, int max);       /* the full level's frame-time graph: recent game-frame durations, oldest first */
}
#include "metrics.h"   /* (MetricsSnapshot: the full level's HUD) */
#include "game_lang.h"   /* (GAME-LANG) the Game page's language row */
extern "C" {
const char *window_present_mode(void);   /* window.c: vsync, mailbox or immediate */
/* window.c (Senran v13): frame generation 30 to 60 -- on: the saved "framegen" preference is live in
 * the presenter; stats: the real (base) fps, the output fps with generated frames, the generation
 * cost in ms, and whether it is actually generating now (effective: 0 while auto-off, e.g. the GPU
 * saturated at render scale >= 2) */
int window_framegen_on(void); int window_framegen_requested(void); int window_framegen_mult(void);
void window_framegen_stats(float *base_fps, float *out_fps, float *ms, int *effective);
void window_framegen_info(int *base, int *mult, int *target, float *panel_hz);   /* v90 matrix + panel cap */
int display_native_requested_rate(void); /* display.c: requested 30 | 45 | 60, even in movie fallback */
int display_frame_rate_60(void);         /* display.c: effective rate above 30 */
int display_frame_rate(void);            /* display.c: the rate the game runs at now (30 | 60 | 120) */
int display_frame_rates_allowed(void);   /* display.c: the pack's allowed rates, a mask of frame_rates.h FR_* */
int display_frame_rates_fast(void);      /* display.c: those at which the game runs faster (RECOMP_FRAME_RATES_FAST) */
int gfx_gpu_fsr_active(void);            /* gfx_gpu.c: FSR upscales the frame */
double gfx_gpu_fence_busy_ms(void);      /* gfx_gpu.c (Senran v11): RECOMP_GPU_FENCE_STATS busy ms/frame, -1: none */
void gfx_gpu_fence_set_wanted(int on);   /* gfx_gpu.c (Senran v14): fence marks only while the HUD GPU row shows */
/* settings.c */
int settings_has(const char *key);
int settings_own_has(const char *key); void settings_set_own(const char *key, const char *v);   /* (settings.h: the game's own file -- a game with fast frame rates keeps its rate there) */
int settings_int(const char *key, int def); int mapped_cache_default(void); /* v107 gfx_gpu.c */
double settings_float(const char *key, double def);
void settings_set_int(const char *key, int v);
void settings_set_float(const char *key, double v);
void settings_set_str(const char *key, const char *v);
const char *settings_str(const char *key, const char *def, char *buf, int bufsize);
int settings_save(void);
int settings_reset_all(const char *const *keep);
extern const char *const settings_default_keep[];
}

/* (UI-02b) a device choice by name: "Automatic" (the first one), each connected device, and the chosen one marked "not
 * connected" while it isn't (the game then uses the first one) -- key: "pad_device" or "camera_device" */
static void save_settings(void);   /* (below) */
extern "C" void window_osb_apply_custom(OsbLayout *L, float w, float h, int mode);   /* window.c: macro slots + label/pos/scale (v44: osb_rows previews them) */
static void hud_edit_end(void); static void hud_edit_cancel(void);   /* (Senran v12, below: the HUD position edit) */
static volatile bool g_value_edit;   /* (UI-04: a value is being edited with the pad / the keys -- Esc ends that, not the menu: overlay_modal_open) */
static void device_choice(const char *id, const char *key, const std::vector<std::string> &names) {
	char want[128]; settings_str(key, "", want, sizeof want);
	std::vector<std::string> opts{ui_tr("ctrl.in_auto")}; for (const std::string &n : names) opts.push_back(n);
	int cur = 0;
	if (want[0]) {
		cur = -1;
		for (size_t i = 0; i < names.size(); i++) if (device_same(names[i].c_str(), want, 1)) cur = (int)i + 1;
		if (cur < 0) { opts.push_back(std::string(want) + " " + ui_tr("ctrl.not_connected")); cur = (int)opts.size() - 1; }
	}
	std::vector<std::string> ls; for (size_t i = 0; i < opts.size(); i++) ls.push_back(opts[i] + "##" + id + std::to_string(i));
	std::vector<const char *> cs; for (const std::string &l : ls) cs.push_back(l.c_str());
	int v = cur;
	if (ui::segmented(cs.data(), (int)cs.size(), &v) && v != cur) {
		if (v == 0) settings_set_str(key, "");
		else if (v <= (int)names.size()) settings_set_str(key, names[v - 1].c_str());
		save_settings();
	}
}
static std::vector<std::string> pad_list(void) {
	std::vector<std::string> v; int n = 0; SDL_JoystickID *ids = SDL_GetGamepads(&n);
	for (int i = 0; ids && i < n; i++) { const char *nm = SDL_GetGamepadNameForID(ids[i]); v.push_back(nm ? nm : "Controller"); }
	SDL_free(ids); return v;
}
static std::vector<std::string> camera_list(void) {
	std::vector<std::string> v;
	if (!SDL_WasInit(SDL_INIT_CAMERA) && !SDL_InitSubSystem(SDL_INIT_CAMERA)) return v;
	int n = 0; SDL_CameraID *ids = SDL_GetCameras(&n);
	for (int i = 0; ids && i < n; i++) { const char *nm = SDL_GetCameraName(ids[i]); v.push_back(nm ? nm : "Camera"); }
	SDL_free(ids); return v;
}
/* (U7) a settings row's mark: "default" while the value equals the shared default (setting_defaults.h), else the
 * row's timing note -- "next scene" (render scale applies at the game's next scene) or "after restart" (values the
 * game reads only at start) */
static const char *note_str(const char *key, const char *cur, const char *when = nullptr) {
	const char *d = setting_default(key);
	if (d && cur && !strcmp(d, cur)) return ui_tr("mark.default");
	return when;
}
static const char *note_s(const char *key, const char *when = nullptr) {
	const char *d = setting_default(key);
	char b[64]; settings_str(key, d ? d : "", b, sizeof b);
	return note_str(key, b, when);
}
static const char *note_int(const char *key, long long v, const char *when = nullptr) {
	char b[24]; std::snprintf(b, sizeof b, "%lld", v);
	return note_str(key, b, when);
}
static const char *note_flt(const char *key, double v, const char *when = nullptr) {
	char b[32]; std::snprintf(b, sizeof b, "%g", v);
	return note_str(key, b, when);
}
/* (U12b) a translated label with its ImGui id suffix ("Off" + "##ar" -> "Aus##ar"), in the caller's buffer */
static const char *tr_suf(const char *txt, const char *suf, char *buf, size_t n) { std::snprintf(buf, n, "%s%s", txt, suf); return buf; }
/* Senran v49: flow-wrap a row of buttons/text inside a settings control column (the macro
 * toggles overflowed into the help pane on the phone: a fixed 4-per-line SameLine chain has
 * no sideways scroll). Construct at the line's start, call button()/text() right before each
 * item: it SameLines only while the item still fits the column, else the item starts a new
 * line and the page scrolls vertically. A single item wider than the column is capped by
 * the caller (segmented does) or wraps as text. */
struct FlowRow {
	float avail, next; bool first;
	FlowRow() : avail(ImGui::GetContentRegionAvail().x), next(0), first(true) {}
	void place(float w) {
		const float sp = ImGui::GetStyle().ItemSpacing.x;
		if (w > avail) w = avail;   /* v80: one item never wider than the column */
		if (!first && next + sp + w <= avail + 0.5f) { ImGui::SameLine(); next += sp + w; }
		else next = w;
		first = false;
	}
	void button(const char *label) { float w = ImGui::CalcTextSize(label, nullptr, true).x + 2.0f * ImGui::GetStyle().FramePadding.x; place(w); if (w > avail) ImGui::SetNextItemWidth(avail); }
	void text(const char *s) { place(ImGui::CalcTextSize(s).x); }
};

/* (U8) the last settings save's result: the foot says "Settings could not be saved" in ui::error until a later save
 * succeeds */
static bool g_save_failed;
static void save_settings(void) { g_save_failed = settings_save() == 0; }

static ImGuiContext *g_ctx;
static bool g_has_window;      /* overlay_init was given a real SDL_Window: the platform backend is live */
static SDL_Window *g_window;   /* that window (its display's content scale: render_frame's scale) */
static ImGuiStyle g_base_style; /* the look at scale 1 (ui::apply(15, 1)): every scale is applied from it, never compounded */
static char g_sys_locale[16] = "";   /* (U12b) the system locale for menu_lang "auto"; the language row re-applies it live */
static float g_ui_scale = 1.0f; /* the scale in effect (ui_scale.h) */
/* written by the window thread, read by the game thread (display.c's pause, window.c's audio): atomic,
 * like every other flag that crosses those threads (rscale_req, osd_level_v). g_paused: Game > Pause
 * in the menu bar -- the game held (display.c, as for the menu) with nothing but a banner on screen */
static std::atomic<bool> g_open, g_want_quit, g_want_capture, g_paused;
static std::atomic<bool> g_intro;                 /* the touch card is up (the game paused under it) */
static void intro_end(void); static void build_intro(void);
static std::atomic<bool> g_prep_card;             /* the shader prep card is up (in the menu's open state: the game paused, input to the card) */
static int g_prep_demo[3] = {-1, 0, 0};           /* RECOMP_OVERLAY_DUMP_UI=prep: the card with these numbers (done, total, seconds left) */
static void build_prep(void); static void build_prep_corner(float w, float hgt, int done, int total);
static std::atomic<bool> g_quit_card;             /* the quit card is (overlay_quit_confirm) */
static std::atomic<int> g_layout_ask, g_layout_answer;   /* the layout card: asked, and its answer (1 touch, 2 PS TV) */
static bool g_layout_card, g_layout_remember;

static void fb_launcher_start_tick(bool force = false);   /* v182: token/cover dibaca di overlay_init, sebelum present pertama */
int overlay_init(SDL_GPUDevice *device, SDL_Window *window, SDL_GPUTextureFormat color_fmt) {
	if (!device) return 0;
	if (g_ctx) {   /* window.c calls this once at start-up; a repeat (proses reuse) tetap membaca token cover sebelum present */
		if (window) { ImGui::SetCurrentContext(g_ctx); fb_launcher_start_tick(true); }
		return 1;
	}
	IMGUI_CHECKVERSION();
	g_ctx = ImGui::CreateContext();
	ImGui::SetCurrentContext(g_ctx);
	ImGuiIO &io = ImGui::GetIO();
	io.IniFilename = nullptr;   /* never write imgui.ini into the game's own run directory */
	/* (keyboard/gamepad navigation: set per frame in render_frame -- on with the full menu only) */
	ui::load_system_font(io);   /* an explicit face: without one, ImGui 1.92's own automatic choice (vector vs. bitmap)
		depends on a DPI scale the headless path never sets, and picks a degenerate (zero-size) one */
	ui::apply(15.0f, 1.0f);     /* the launcher's look (ui_theme.h), a point smaller: the menu sits over a 960x544 game */
	/* (U12a) the menu's language: menu_lang, "auto" = the system's preference */
	char ml[8]; const char *pref = settings_str("menu_lang", "auto", ml, sizeof ml);
	int nloc = 0; SDL_Locale **locs = SDL_GetPreferredLocales(&nloc);
	const char *lc = locs && nloc > 0 && locs[0] && locs[0]->language ? locs[0]->language : NULL;   /* (U12b) kept for the language row's live switch */
	if (lc) snprintf(g_sys_locale, sizeof g_sys_locale, "%s", lc);
	ui_text_lang_load(pref, g_sys_locale[0] ? g_sys_locale : NULL);
	g_base_style = ImGui::GetStyle(); g_ui_scale = 1.0f;   /* (scaled per window size in render_frame: ui_scale.h) */
	g_has_window = window != nullptr; g_window = window;
	if (g_has_window && !ImGui_ImplSDL3_InitForSDLGPU(window)) { ImGui::DestroyContext(g_ctx); g_ctx = nullptr; return 0; }
	imedlg_set_ui_ready(g_has_window);   /* (HLE-LIB-05: a window can show the IME card) */
	/* (U12c) the pad is the host's: window.c routes its events here and savedlg_ui's feed makes them ImGui keys;
	 * the backend opens no pads of its own (its list went stale for a pad connected after this point, and its
	 * empty list cleared HasGamepad every frame -- the whole menu and the save dialog lost the controller) */
	if (g_has_window) ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);
	ImGui_ImplSDLGPU3_InitInfo info = {};
	info.Device = device; info.ColorTargetFormat = color_fmt; info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
	if (!ImGui_ImplSDLGPU3_Init(&info)) {
		if (g_has_window) ImGui_ImplSDL3_Shutdown();
		ImGui::DestroyContext(g_ctx); g_ctx = nullptr;
		return 0;
	}
	/* v182: token FREE BATTLE dibaca SEKARANG (sebelum present
	 * pertama), bukan menunggu build_closed pertama -- menu/
	 * intro/prep/layout yang terbuka lebih dulu tidak membuka
	 * celah title/logo terlihat. MAIN tanpa token: tick hanya
	 * mencatat tanpa cover. Headless tanpa window: tidak arm. */
	if (g_has_window) fb_launcher_start_tick(true);
	return 1;
}
void overlay_shutdown(void) {
	if (!g_ctx) return;
	ImGui::SetCurrentContext(g_ctx);
	ImGui_ImplSDLGPU3_Shutdown();
	if (g_has_window) ImGui_ImplSDL3_Shutdown();
	ImGui::DestroyContext(g_ctx);
	g_ctx = nullptr; g_has_window = false; g_open = false; g_want_quit = false; g_want_capture = false; g_paused = false;
}

int overlay_is_open(void) { return g_ctx && g_open; }
/* every pause goes through here: display.c freezes the game's clock for exactly the time the menu is up
 * or Game > Pause is on, whichever lasts longer (overlay_game_paused is what display.c and window.c's
 * audio actually poll). Pengecualian preload Free Battle: panel native terbuka (g_open, input panel
 * lewat overlay) tapi guest TIDAK dipause -- boot jalan di belakang panel sampai Mulai/Kembali.
 * Panel Nirkabel/setting tetap mempause seperti biasa (fb_preload_choosing hanya saat preload). */
static void apply_pause(void) { display_set_paused(g_paused || (g_open && !fb_preload_choosing())); }
void overlay_open(void) { if (g_ctx && !fb_cover_visible() && !fb_preload_choosing()) { intro_end(); g_open = true; apply_pause(); } }   /* (F10 over the touch card: it's skipped; cover/preload Free Battle: menu setting tidak membuka celah/mempause boot) */
static void intro_end(void) {   /* the touch card, done or skipped: never again */
	if (!g_intro) return;
	g_intro = false; settings_set_int("touch_intro_shown", 1); save_settings();
	g_paused = false; apply_pause();
}
int overlay_intro_up(void) { return g_ctx && g_intro; }   /* (INTRO-01) */
void overlay_intro_skip(void) { if (g_ctx) intro_end(); }
void overlay_close(void) {   /* closing the menu resumes: a Game > Pause doesn't outlive it */
	if (fb_preload_choosing()) {
		/* Back/Escape/F10 di panel preload = Kembali: tutup game
		 * ke launcher, battle tidak start, tidak bocor ke title/
		 * Dojo manual, save tidak disentuh (Continue ditahan,
		 * load belum dijawab). Panel tetap tampil sampai proses
		 * :game keluar (window.c overlay_wants_quit). */
		fprintf(stderr, "freebattle preload: Kembali (Back/Escape) dari panel, tutup game ke launcher tanpa start battle generation=%d\n",
		        fb_shortcut_generation());
		fb_shortcut_cancel_all();
		g_want_quit = true;
		return;
	}
	hud_edit_end();   /* (Senran v12) closing mid-edit keeps the dragged HUD position (saved once) */
	if (g_layout_card) { g_layout_card = false; g_layout_ask = 0; g_layout_answer = 1; }   /* (Escape on the layout card: touch, the default) */
	intro_end();
	if (g_prep_card) { g_prep_card = false; gfx_gpu_shader_prep_skip(); }   /* (the card closed before the builds were done: Skip) */
	g_quit_card = false;
	g_open = false; g_paused = false; apply_pause();
}
void overlay_toggle(void) { if (g_open) overlay_close(); else overlay_open(); }
void overlay_set_paused(int on) { if (g_ctx) { g_paused = on != 0; apply_pause(); } }
int overlay_game_paused(void) { return g_ctx && (g_paused || (g_open && !fb_preload_choosing())); }   /* preload: boot tidak dipause */
int overlay_wants_quit(void) { return g_want_quit.exchange(false); }
int overlay_quit_confirm(void) {   /* (window.c, on a request to close the window) 1: the card is up now; 0: it already was, or can't be: quit */
	if (!g_ctx || !g_has_window || g_quit_card) return 0;
	g_quit_card = true; overlay_open(); return 1;
}
/* quitting a game the launcher started (ATIV_LAUNCHER, hub.cpp) returns to the launcher's library, which comes to the
 * front: the button says so */
static const char *quit_label(void) { return std::getenv("ATIV_LAUNCHER") ? ui_tr("foot.quit_launcher") : ui_tr("foot.quit_game"); }
int overlay_wants_capture(void) { return g_want_capture.exchange(false); }

extern "C" { int window_kb_count(void); const char *window_kb_label(int i); const char *window_kb_group(int i); const char *window_kb_key_name(int i);
             void window_kb_bind(int i, SDL_Keycode k); void window_kb_reset(void); int window_kbm_active(void); SDL_Keycode window_kb_key(int i); }
extern "C" { int window_pad_count(void); const char *window_pad_label(int i); const char *window_pad_button_name(int i);
             int window_pad_bind(int i, int button); void window_pad_reset(void);
             const char *window_pad_group(int i); int window_pad_order(int k); }
static int g_rebind = -1;   /* the Controls page's Rebind: the next key pressed goes to this action */
static int g_pad_rebind = -1;   /* (U11) the Controller buttons' Change: the next pad button goes to this action */
int overlay_pad_capturing(void) { return g_pad_rebind >= 0; }   /* (PAD-MAP: window.c leaves the PS button's press to the capture) */
void overlay_process_event(const SDL_Event *event) {
	if (!g_ctx || !g_has_window) return;
	if (g_rebind >= 0 && event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat) { window_kb_bind(g_rebind, event->key.key); g_rebind = -1; return; }   /* (Escape and F10 close the menu first: window.c) */
	if (g_pad_rebind >= 0) {   /* (U11) the pad capture: the next pad button becomes the binding and reaches nothing;
	                            * a nameless button (a paddle, Misc) is refused and keeps the capture; a trigger pulled
	                            * past ~37% is a button too, and Guide (PAD-MAP); Escape or B cancels (a gamepad press
	                            * would be a binding, so cancel is the keyboard's) */
		if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) { if (window_pad_bind(g_pad_rebind, event->gbutton.button)) g_pad_rebind = -1; return; }
		if (event->type == SDL_EVENT_GAMEPAD_BUTTON_UP) return;
		if (event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (event->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || event->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) {
			if (event->gaxis.value > 12000 && window_pad_bind(g_pad_rebind, event->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER ? PAD_TRIGGER_RIGHT : PAD_TRIGGER_LEFT)) g_pad_rebind = -1;
			return;
		}
		if (event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat && (event->key.key == SDLK_ESCAPE || event->key.key == SDLK_B)) { g_pad_rebind = -1; return; }
	}
	ImGui::SetCurrentContext(g_ctx);
	/* (KB-MAP) the PS button's key closes the menu it opened (window.c), as a pad's Guide does -- not while a key or a
	 * button is being bound, a text field has the keys, or a dialog is up */
	if (event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat && g_pad_rebind < 0 && !ImGui::GetIO().WantTextInput && !overlay_modal_open()
	    && event->key.key == window_kb_key(KB_PS) && event->key.key != SDLK_UNKNOWN) { overlay_close(); return; }
	/* the save dialog's pad (SAVE-DLG-01): the pad events routed here become the dialog's ImGui keys --
	 * the SDL3 backend's own gamepad list goes stale when a pad connects after the overlay's first frame,
	 * so the dialog cannot rely on it for key state (savedlg_ui.cpp's header comment) */
	if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event->type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
		savedlg_ui_gamepad_button(event->gbutton.button, event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
		return;
	}
	if (event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION) { savedlg_ui_gamepad_axis(event->gaxis.axis, event->gaxis.value); return; }
	ImGui_ImplSDL3_ProcessEvent(event);
}
/* (U6) g_prefs_epoch: a reset changes settings under the pages' feet, so the once-loaded page values re-read it.
 * g_modal_open: the reset dialog is up -- window.c must leave Esc to it (the dialog cancels, not the menu). */
static int g_prefs_epoch;
static bool g_modal_open;

/* ---- the settings both the full menu's pages and the menu bar's menus edit: read once from settings.c
 * (it has no "changed since" signal, and a slider mid-drag must not snap back to the file's value on the
 * next frame), then this copy is the live value and every edit saves at once. One setter per key, so
 * the page and the menu can't drift apart. The values with a live owner elsewhere (render scale,
 * aspect, fullscreen, the overlay level) are read from that owner every frame instead. */
static struct { bool loaded; float fov, view, scen, chr, tcs, gyro_sens, vol; int fr, gyro, gyro_flat; } P;
static void prefs_load(void) {
	if (P.loaded) return;
	char b[16];
	P.fov = (float)settings_float("fov", 1.0); P.fr = fr_setting_for(settings_int("frame_rate", 30), settings_own_has("frame_rate"), display_frame_rates_fast());
	P.view = (float)settings_float("view_distance", 1.0);
	P.scen = (float)settings_float("scenery_detail", 1.0);
	P.chr = (float)settings_float("character_detail", 1.0);
	P.tcs = (float)settings_float("touch_cursor_speed", 1.0);
	P.gyro = settings_int("gyro", 1); P.gyro_flat = !strcmp(settings_str("gyro_pose", "upright", b, sizeof b), "flat");
	P.gyro_sens = (float)settings_float("gyro_sens", 1.0);
	P.vol = (float)settings_float("volume", 1.0);
	P.loaded = true;
}
static void set_fov(float v) { P.fov = v; settings_set_float("fov", v); save_settings(); }
static void set_view(float v) { P.view = v; settings_set_float("view_distance", v); save_settings(); }
static void set_scen(float v) { P.scen = v; settings_set_float("scenery_detail", v); save_settings(); }
static void set_chr(float v) { P.chr = v; settings_set_float("character_detail", v); save_settings(); }
/* the per-game options this game's hooks honour, from its conf (RECOMP_GAME_OPTIONS in RUN_ENV, e.g. "fov,view_distance"):
 * a row is shown only where it does something -- Uncharted's view distance and Killzone's scenery detail are different
 * hooks, and Shovel Knight has none */
static bool game_option(const char *name) {
	const char *e = std::getenv("RECOMP_GAME_OPTIONS"); if (!e) return false;
	const size_t n = std::strlen(name);
	for (const char *p = e; (p = std::strstr(p, name)); p += n)
		if ((p == e || p[-1] == ',' || p[-1] == ' ') && (p[n] == 0 || p[n] == ',' || p[n] == ' ')) return true;
	return false;
}
static void set_frame_rate(int fr) {   /* a game with fast rates keeps its choice to itself (frame_rates.h fr_setting_for) */
	P.fr = fr;
	/* v90: framegen is no longer mutually exclusive (45->90, 60->120); an
	 * invalid stored combo stays stored but inactive and labelled, never
	 * silently rewritten here */
	if (display_frame_rates_fast()) { char b[8]; std::snprintf(b, sizeof b, "%d", fr); settings_set_own("frame_rate", b); } else settings_set_int("frame_rate", fr); save_settings(); }
static void set_tcs(float v) { P.tcs = v; settings_set_float("touch_cursor_speed", v); save_settings(); }
static void set_gyro(int on) { P.gyro = on != 0; settings_set_int("gyro", P.gyro); save_settings(); }
static void set_gyro_pose(int flat) { P.gyro_flat = flat != 0; settings_set_str("gyro_pose", flat ? "flat" : "upright"); save_settings(); }
static void set_gyro_sens(float v) { P.gyro_sens = v; settings_set_float("gyro_sens", v); save_settings(); }
static void set_volume(float v) { P.vol = v; settings_set_float("volume", v); save_settings(); }   /* window.c applies it to every output port */
/* ---- (Senran v12) the performance HUD's settings: one owner for the Performance page, the menu bar
 * and F1, so they cannot drift. Precedence: a value saved in-game wins over the Setup/preset env
 * (RECOMP_OSD / RECOMP_HUD_GAMEHUB), which is only the first-run default; headless, the env wins
 * (metrics.c's metrics_osd_level resolves the same way). The master toggle drives the OSD level
 * 2/0 so metrics.c's sampler runs exactly while the HUD is on. */
static bool hud_headless(void) { const char *h = std::getenv("RECOMP_HEADLESS"); return h && *h && *h != '0'; }
static bool hud_env_on(void) {
	const char *g = std::getenv("RECOMP_HUD_GAMEHUB");
	if (g && *g) return *g != '0';
	const char *o = std::getenv("RECOMP_OSD");
	return o && std::atoi(o) != 0;
}
static bool hud_display_on(void) {
	if (hud_headless()) return metrics_osd_level() != 0;
	if (settings_has("hud_display")) return settings_int("hud_display", 0) != 0;
	if (settings_has("osd")) return settings_int("osd", 0) != 0;   /* the legacy segmented pick, until the master is used */
	return hud_env_on();
}
static bool hud_opt(const char *key) { return settings_int(key, 1) != 0; }   /* hud_cpu/gpu/power/fps/graph/ram/tmp, default on */
static bool hud_any_saved(void) {
	static const char *const keys[] = {"hud_display", "hud_cpu", "hud_gpu", "hud_power", "hud_fps", "hud_graph", "hud_ram", "hud_tmp", "hud_perf_layout", "hud_x", "hud_y"};
	for (const char *k : keys) if (settings_has(k)) return true;
	return false;
}
/* the GameHub-style panel (build_hud_gamehub) vs the desktop full overlay: the env preset, or --
 * once any HUD setting has been saved in-game -- the panel those settings configure */
static bool hud_gamehub_on(void) {
	if (!hud_headless() && hud_any_saved()) return true;
	const char *e = std::getenv("RECOMP_HUD_GAMEHUB");
	return e && *e && *e != '0';
}
static int g_hud_osd_seen = -1;   /* the OSD level this file last set/saw: an outside change is F1 (metrics_osd_cycle) */
static void set_hud_display(bool on) {
	metrics_osd_set(on ? 2 : 0); g_hud_osd_seen = on ? 2 : 0;
	settings_set_int("hud_display", on ? 1 : 0); settings_set_int("osd", on ? 2 : 0); save_settings();
}
/* F1 (window.c -> metrics_osd_cycle, 0<->2) persists through here, so hud_display never desyncs */
static void hud_sync_external(void) {
	const int lvl = metrics_osd_level();
	if (g_hud_osd_seen < 0) { g_hud_osd_seen = lvl; return; }
	if (lvl == g_hud_osd_seen) return;
	if (hud_headless()) { g_hud_osd_seen = lvl; return; }   /* a scripted run saves nothing */
	set_hud_display(lvl != 0);
}
/* the position edit (Performance > Edit position): the panel is dragged in the menu (build_hud_gamehub's
 * ghost shows even with the master off); hud_x/hud_y (0..1 of the panel's travel) save once, when a
 * drag ends or the edit is finished -- never per frame */
static bool g_hud_edit, g_hud_dirty;
static float g_hud_ex, g_hud_ey;
static float hud_clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static float hud_pos_x(void) { return hud_clamp01(g_hud_edit ? g_hud_ex : (float)settings_float("hud_x", 0.0)); }
static float hud_pos_y(void) { return hud_clamp01(g_hud_edit ? g_hud_ey : (float)settings_float("hud_y", 0.0)); }
static void hud_edit_begin(void) {
	g_hud_ex = hud_clamp01((float)settings_float("hud_x", 0.0));
	g_hud_ey = hud_clamp01((float)settings_float("hud_y", 0.0));
	g_hud_edit = true; g_hud_dirty = false;
}
static void hud_edit_save(void) {
	if (!g_hud_dirty) return;
	settings_set_float("hud_x", hud_clamp01(g_hud_ex)); settings_set_float("hud_y", hud_clamp01(g_hud_ey));
	save_settings(); g_hud_dirty = false;
}
static void hud_edit_end(void) { if (g_hud_edit) { hud_edit_save(); g_hud_edit = false; } }
static void hud_edit_cancel(void) { g_hud_edit = false; g_hud_dirty = false; }   /* a settings reset: nothing re-saved */
/* (Senran v12) sharpness as a 0-5 slider over the existing "sharpen" key (post.c reads it every
 * present; a saved value wins over RECOMP_SHARPEN there). Level 2 is the old 0.35 default. */
static const float k_sharp_levels[6] = {0.0f, 0.18f, 0.35f, 0.55f, 0.75f, 1.0f};
static float sharp_effective(void) {
	const char *k = std::getenv("RECOMP_SHARPEN");
	if (hud_headless() && k) return (float)std::atof(k);
	if (settings_has("sharpen")) return (float)settings_float("sharpen", 0.35);
	return k ? (float)std::atof(k) : 0.35f;
}
static int sharp_level(void) {
	const float v = sharp_effective(); int best = 0;
	for (int i = 1; i < 6; i++) if (std::fabs(v - k_sharp_levels[i]) < std::fabs(v - k_sharp_levels[best])) best = i;
	return best;
}
static void sharpness_row(const char *id) {   /* the Display and Performance pages share it (different ids) */
	ui::row(ui_tr("display.sharpening"), ui_tr("perf.sharpness_help"), note_flt("sharpen", sharp_effective()));
	/* the thumb keeps its fractional place while dragged/stepped (the pad steps 0.25), the saved
	 * level snaps to the nearest step at once, and the thumb snaps when the drag/edit ends */
	static float sv = -1.0f; static int committed = -1; static bool active;
	const int lvl = sharp_level();
	if (sv < 0.0f || (!active && lvl != committed)) { sv = (float)lvl; committed = lvl; }
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (ui::slider_float(id, &sv, 0.0f, 5.0f, "%.0f / 5")) {
		int nl = (int)std::lround(sv); if (nl < 0) nl = 0; if (nl > 5) nl = 5;
		if (nl != committed) { committed = nl; settings_set_float("sharpen", k_sharp_levels[nl]); save_settings(); }
	}
	active = ImGui::IsItemActive();
	if (ImGui::IsItemDeactivatedAfterEdit() || ui::edit_done()) { sv = (float)committed; active = false; }
}
/* (Senran v13) the render scale mode's effective value: a value saved in-game wins over
 * RECOMP_MIXED_2D (the Setup Render choice's default), headless the env wins -- the sharpen/hud
 * precedence above, so the Display row shows what gfx_gpu.c will actually do at the next scene */
static int render_scale_mode_effective(void) {
	if (!hud_headless() && settings_has("render_scale_mode")) return settings_int("render_scale_mode", 0) ? 1 : 0;
	const char *e = std::getenv("RECOMP_MIXED_2D");
	if (e && *e) return std::atoi(e) != 0 ? 1 : 0;
	return settings_int("render_scale_mode", 0) ? 1 : 0;
}
/* (Senran v13) frame generation 30 to 60, shared by the Display and Performance pages (different
 * ids): the toggle is the saved "framegen" preference (default off; window.c reads it every
 * present, so it applies at once), the status line is window.c's live base vs output fps and the
 * generation cost, and at render scale 2x or above (wanted or already live) the auto-off warning
 * shows -- the preference is kept, generation resumes by itself back at 1x */
static void framegen_row(const char *id) {
	ui::row(ui_tr("perf.framegen"), ui_tr("perf.framegen_help"), note_int("framegen", settings_int("framegen", 0)));
	/* v90 multiplier choice: only the pairs valid for the requested base are
	 * offered (30: 1.5x/2x, 45/60: 2x); a stored invalid combo shows as
	 * inactive in the status and is left stored, not rewritten. */
	{ const int base = display_native_requested_rate();
	  const int raw = settings_int("framegen", 0);
	  int vals[3] = {0, 150, 200}; char lab0[32], lab1[32], lab2[32];
	  std::snprintf(lab0, sizeof lab0, "%s##fg", ui_tr("common.off"));
	  std::snprintf(lab1, sizeof lab1, "1.5x (%d\xe2\x86\x92%d)##fg", base, base * 3 / 2);
	  std::snprintf(lab2, sizeof lab2, "2x (%d\xe2\x86\x92%d)##fg", base, base * 2);
	  const char *names[3]; int offer[3], n = 0, v = -1;
	  names[n] = lab0; offer[n++] = 0;
	  if (base == 30) { names[n] = lab1; offer[n++] = 150; }
	  if (base == 30 || base == 45 || base == 60) { names[n] = lab2; offer[n++] = 200; }
	  const int cur = raw == 1 && base == 30 ? 200 : raw;   /* legacy 1 = 2x at base 30 */
	  for (int i = 0; i < n; i++) if (offer[i] == cur) v = i;
	  (void)vals;
	  char segid[48]; std::snprintf(segid, sizeof segid, "%s", id);
	  if (ui::segmented(names, n, &v) && v >= 0) { settings_set_int("framegen", offer[v]); save_settings(); }
	}
	float base_fps = 0.0f, out_fps = 0.0f, ms = 0.0f; int effective = 0;
	window_framegen_stats(&base_fps, &out_fps, &ms, &effective);
	int fg_base = 0, fg_mult_v = 0, fg_target_v = 0; float panel_hz = 60.0f;
	window_framegen_info(&fg_base, &fg_mult_v, &fg_target_v, &panel_hz);
	char b[256]; std::snprintf(b, sizeof b, ui_tr("perf.framegen_status"), (double)base_fps, (double)out_fps, (double)ms);
	const char *state = effective ? ui_tr("perf.framegen_active")
		: window_framegen_requested() ? ui_tr("perf.framegen_invalid") : ui_tr("common.off");
	ImGui::TextDisabled("%s (%s)", b, state);
	if (effective && fg_target_v > 0) {   /* submitted vs panel cap disclosure */
		char c[192]; std::snprintf(c, sizeof c, ui_tr("perf.framegen_panel"), fg_base, fg_target_v, (double)panel_hz);
		ImGui::PushTextWrapPos(0.0f); ImGui::TextDisabled("%s", c); ImGui::PopTextWrapPos();
	}
	if (gfx_gpu_render_scale() >= 4 || gfx_gpu_render_scale_wanted() >= 4) {
		ImGui::PushTextWrapPos(0.0f); ImGui::TextColored(ui::warn, "%s", ui_tr("perf.framegen_warn2x")); ImGui::PopTextWrapPos();
	}
}

/* ---- the host's own hotkeys, one table: the Help page's Shortcuts list and the Controls page's second
 * table both draw it (the game's controls are window.c's ctrl_rows; these are the keys window.c binds
 * beside them -- keep in sync with its event loop). The bar's own shortcut texts name the same keys. */
#ifndef __ANDROID__
static const char *const g_shortcuts[][3] = {
	{"sb.menu", "sb.menu_kbd", "sb.menu_pad"},
	{"sb.osd", "F1", "-"},
	{"sb.res", "F2", "-"},
	{"sb.lamp", "F7", "-"},
	{"sb.capture", "F12", "-"},
	{"sb.mark", "F5", "-"},
	{"sb.gyro", "-", "R3"},
};
#endif
static void volume_slider(void) {   /* (the bar's Game menu) */
	prefs_load();
	float pct = P.vol * 100.0f;
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
	if (ui::slider_float("##vol", &pct, 0.0f, 100.0f, "%.0f%%")) set_volume(pct / 100.0f);
}
/* render scale labels: "3x  2880 x 1632" (the 960x544 frame's size at n), and the scale that matches the
 * window: the smallest whose frame is at least the window's pixel height (Vita frames are 16:9-ish, so
 * height decides in the fit aspect), capped at the backend's maximum */
/* render scales in half units (gfx_gpu.c: 2 = 1x, 3 = 1.5x, 4 = 2x, ... 12 = 6x); the picks */
static const int g_scale_steps[] = { 2, 3, 4, 6, 8, 10, 12 };
static void scale_label(char *b, size_t n, int k2) { std::snprintf(b, n, "%gx   %d x %d%s", k2 * 0.5, (960 * k2 + 1) / 2, (544 * k2 + 1) / 2, k2 == 8 ? "  (4K)" : ""); }
static int scale_for_window(void) {   /* half units */
	uint32_t w, h; window_pixel_size(&w, &h);
	if (!h) return 0;
	int k = (int)((h + 543) / 544) * 2; if (k < 2) k = 2; if (k > gfx_gpu_render_scale_max()) k = gfx_gpu_render_scale_max();
	return k;
}
static const char *const g_aspect_names[3] = {"aspect.fit", "aspect.stretch", "aspect.fill"};   /* (U12b: catalog ids -- the call sites run ui_tr) */

/* ---- the full menu's pages: settings rows (ui_theme.h) -- what a setting is, a line on what it does, its
 * control on the right. Each reads its live value from its owner every frame (gfx_gpu.c, window.c,
 * metrics.c, settings.c, or P above) and calls that owner's setter the moment the control changes. */
static void slider_row(const char *id, float *v, float lo, float hi, const char *fmt, ImGuiSliderFlags fl = 0) {
	ImGui::SetNextItemWidth(-FLT_MIN);
	ui::slider_float(id, v, lo, hi, fmt, fl);
}
static void section_label(const char *s);   /* defined below (Controls/Help) */

/* ---- Senran v110 settings skin (Nelliel's UI-element sheet): atlas
 * 4x5 of 512x256 cells (make_settings_skin.py): panel texture, frame
 * corner, rope knot, edge strip, active/inactive tab, banner, resume,
 * off/on, checkbox on/off, gold/brown plates, capture/quit, slider
 * track/knob, rope divider, ribbon. Baked text blanked in the atlas;
 * localized labels draw on top. No backdrop cells: behind the panel is
 * clean dark plain (v110). One custom rect in the font atlas; if the
 * add ever fails the flat palette still draws a readable menu. */
enum { SKIN_PANEL, SKIN_CORNER, SKIN_ROPE, SKIN_EDGE, SKIN_TAB_ON, SKIN_TAB_OFF,
	SKIN_BANNER, SKIN_RESUME, SKIN_OFF, SKIN_ON, SKIN_CHECK_ON, SKIN_CHECK_OFF,
	SKIN_GOLD, SKIN_BROWN, SKIN_CAPTURE, SKIN_QUIT, SKIN_TRACK, SKIN_KNOB,
	SKIN_DIVIDER, SKIN_RIBBON };
static ImFontAtlasRectId g_skin = ImFontAtlasRectId_Invalid;
static void skin_load(void) {
	static bool tried; if (tried) return; tried = true;
	int w, h, n; unsigned char *px = stbi_load_from_memory(settings_skin_png, (int)sizeof settings_skin_png, &w, &h, &n, 4);
	if (!px) return;
	if (w != 2048 || h != 1280) { stbi_image_free(px); return; }
	ImFontAtlas *atlas = ImGui::GetIO().Fonts;
	ImFontAtlasRect r; g_skin = atlas->AddCustomRect(w, h, &r);
	if (g_skin != ImFontAtlasRectId_Invalid) {
		ImTextureData *tex = atlas->TexData;
		ImFontAtlasTextureBlockConvert(px, ImTextureFormat_RGBA32, w * 4, (unsigned char *)tex->GetPixelsAt(r.x, r.y), tex->Format, tex->GetPitch(), w, h);
	}
	stbi_image_free(px);
}
/* v111 texture fit: each cell's opaque content box (measured from the
 * atlas; knob's right edge trimmed to the medallion, dropping the track
 * stub baked beside it). Drawing maps the content box -- not the whole
 * 512x256 cell with its transparent margins -- onto the destination, so
 * plates fill their rect and ornaments are not clipped or offset. */
static const float g_skin_box[20][4] = {   /* x0 y0 x1 y1 in cell pixels */
	{0,0,512,256}, {170,18,350,250}, {137,14,353,250}, {62,11,498,256},
	{0,5,512,256}, {23,30,512,256}, {8,7,508,237}, {0,0,488,235},
	{3,24,506,242}, {0,0,497,256}, {145,8,374,249}, {157,10,382,249},
	{0,0,512,256}, {14,26,512,242}, {0,7,499,225}, {8,23,492,256},
	{0,19,489,227}, {134,13,360,238}, {35,0,507,232}, {107,25,411,221} };
/* draw a fraction (fx0..fx1, fy0..fy1 of the content box) of a cell */
static bool skin_cell_uv(ImDrawList *dl, int cell, float fx0, float fy0, float fx1, float fy1,
                         ImVec2 p0, ImVec2 p1, ImU32 col, bool flip_x = false, bool flip_y = false) {
	skin_load();
	ImFontAtlas *atlas = ImGui::GetIO().Fonts; ImFontAtlasRect r;
	if (g_skin == ImFontAtlasRectId_Invalid || !atlas->GetCustomRect(g_skin, &r)) return false;
	const float cw = (r.uv1.x - r.uv0.x) / 4.0f, ch = (r.uv1.y - r.uv0.y) / 5.0f;
	const float *b = g_skin_box[cell];
	const float bx0 = b[0] + (b[2] - b[0]) * fx0, bx1 = b[0] + (b[2] - b[0]) * fx1;
	const float by0 = b[1] + (b[3] - b[1]) * fy0, by1 = b[1] + (b[3] - b[1]) * fy1;
	ImVec2 uv0(r.uv0.x + ((cell % 4) + bx0 / 512.0f) * cw, r.uv0.y + ((cell / 4) + by0 / 256.0f) * ch);
	ImVec2 uv1(r.uv0.x + ((cell % 4) + bx1 / 512.0f) * cw, r.uv0.y + ((cell / 4) + by1 / 256.0f) * ch);
	if (flip_x) { float t = uv0.x; uv0.x = uv1.x; uv1.x = t; }
	if (flip_y) { float t = uv0.y; uv0.y = uv1.y; uv1.y = t; }
	dl->AddImage(atlas->TexRef, p0, p1, uv0, uv1, col);
	return true;
}
static bool skin_cell(ImDrawList *dl, int cell, ImVec2 p0, ImVec2 p1, ImU32 col, bool flip_x = false, bool flip_y = false) {
	return skin_cell_uv(dl, cell, 0, 0, 1, 1, p0, p1, col, flip_x, flip_y);
}
static void skin_tile(ImDrawList *dl, int cell, ImVec2 p0, ImVec2 p1, float tile_w, ImU32 col) {
	if (!(tile_w > 0)) tile_w = 256.0f;
	/* v111: edge tiles crop their UVs instead of squashing the whole cell
	 * into the leftover strip */
	for (float y = p0.y; y < p1.y; y += tile_w * 0.5f)
		for (float x = p0.x; x < p1.x; x += tile_w) {
			const ImVec2 q1(ImMin(x + tile_w, p1.x), ImMin(y + tile_w * 0.5f, p1.y));
			if (!skin_cell_uv(dl, cell, 0, 0, (q1.x - x) / tile_w, (q1.y - y) / (tile_w * 0.5f),
			                  ImVec2(x, y), q1, col)) return;
		}
}
/* v111 9-slice: plate borders/corners/ornaments keep their shape at any
 * button size; only the flat centre stretches. Insets are fractions of
 * the content box (left, right, top, bottom). */
static bool skin_plate9(ImDrawList *dl, int cell, ImVec2 p0, ImVec2 p1, ImU32 col,
                        float il, float ir, float it, float ib) {
	const float w = p1.x - p0.x, h = p1.y - p0.y;
	const float dx = ImMin(w * 0.30f, h * 0.85f), dy = h * 0.30f;
	const float xs[4] = {p0.x, p0.x + dx, p1.x - dx, p1.x};
	const float ys[4] = {p0.y, p0.y + dy, p1.y - dy, p1.y};
	const float us[4] = {0, il, 1 - ir, 1}, vs[4] = {0, it, 1 - ib, 1};
	bool ok = true;
	for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++)
		ok = skin_cell_uv(dl, cell, us[i], vs[j], us[i + 1], vs[j + 1],
		                  ImVec2(xs[i], ys[j]), ImVec2(xs[i + 1], ys[j + 1]), col) && ok;
	return ok;
}
/* ui_theme plate hook: kind == cell index (PlateKind order = atlas order) */
static bool skin_plate_draw(ImDrawList *dl, int kind, ImVec2 p0, ImVec2 p1, bool fx, bool fy, float alpha) {
	const ImU32 col = IM_COL32(255, 255, 255, (int)(255 * (alpha < 0 ? 0 : alpha > 1 ? 1 : alpha)));
	switch (kind) {
	case SKIN_TAB_ON: case SKIN_TAB_OFF: return skin_plate9(dl, kind, p0, p1, col, 0.15f, 0.15f, 0.20f, 0.20f);
	case SKIN_BANNER: return skin_plate9(dl, kind, p0, p1, col, 0.05f, 0.16f, 0.18f, 0.18f);
	case SKIN_RESUME: return skin_plate9(dl, kind, p0, p1, col, 0.13f, 0.13f, 0.18f, 0.18f);
	case SKIN_OFF: return skin_plate9(dl, kind, p0, p1, col, 0.14f, 0.14f, 0.20f, 0.20f);
	case SKIN_ON: return skin_plate9(dl, kind, p0, p1, col, 0.14f, 0.18f, 0.16f, 0.20f);
	case SKIN_GOLD: case SKIN_BROWN: return skin_plate9(dl, kind, p0, p1, col, 0.13f, 0.13f, 0.20f, 0.20f);
	case SKIN_CAPTURE: case SKIN_QUIT: return skin_plate9(dl, kind, p0, p1, col, 0.12f, 0.12f, 0.18f, 0.18f);
	case SKIN_TRACK: {   /* 3-slice: end caps keep shape, centre stretches */
		const float w = p1.x - p0.x, h = p1.y - p0.y, dx = ImMin(w * 0.18f, h * 1.1f);
		bool ok = skin_cell_uv(dl, kind, 0, 0, 0.09f, 1, p0, ImVec2(p0.x + dx, p1.y), col);
		ok = skin_cell_uv(dl, kind, 0.09f, 0, 0.91f, 1, ImVec2(p0.x + dx, p0.y), ImVec2(p1.x - dx, p1.y), col) && ok;
		ok = skin_cell_uv(dl, kind, 0.91f, 0, 1, 1, ImVec2(p1.x - dx, p0.y), p1, col) && ok;
		return ok; }
	case SKIN_KNOB: case SKIN_CHECK_ON: case SKIN_CHECK_OFF: {   /* aspect-preserved, centred */
		const float *b = g_skin_box[kind];
		const float aspect = (b[2] - b[0]) / (b[3] - b[1]);
		float w = p1.x - p0.x, h = p1.y - p0.y;
		if (w / h > aspect) { const float nw = h * aspect; p0.x += (w - nw) * 0.5f; p1.x = p0.x + nw; }
		else { const float nh = w / aspect; p0.y += (h - nh) * 0.5f; p1.y = p0.y + nh; }
		return skin_cell(dl, kind, p0, p1, col, fx, fy); }
	default: return skin_cell(dl, kind, p0, p1, col, fx, fy);
	}
}
static void skin_register(void) { ui::skin_plate = skin_plate_draw; }
/* panel frame: gold corners (mirrored, aspect-preserved), rope knots at
 * the top corners, red/rope edge strips tiled (not stretched) along the
 * top+bottom, ribbon centred on the bottom edge */
static void skin_edge_strip(ImDrawList *dl, float x0, float x1, float yc, float h, bool flip_y) {
	const float seg = h * 1.78f;   /* content aspect: pattern repeats true-size */
	for (float x = x0; x < x1; x += seg) {
		const float qx = ImMin(x + seg, x1);
		if (!skin_cell_uv(dl, SKIN_EDGE, 0, 0, (qx - x) / seg, 1,
		                  ImVec2(x, yc - h * 0.5f), ImVec2(qx, yc + h * 0.5f),
		                  IM_COL32(255, 255, 255, 235), false, flip_y)) return;
	}
}
static void skin_panel_frame(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float em) {
	const float cw = em * 2.4f, chh = cw / 0.78f;   /* corner content aspect */
	skin_edge_strip(dl, p0.x + cw * 0.55f, p1.x - cw * 0.55f, p0.y, em * 0.52f, false);
	skin_edge_strip(dl, p0.x + cw * 0.55f, p1.x - cw * 0.55f, p1.y, em * 0.52f, true);
	skin_cell(dl, SKIN_CORNER, ImVec2(p0.x - em * 0.22f, p0.y - em * 0.22f), ImVec2(p0.x - em * 0.22f + cw, p0.y - em * 0.22f + chh), IM_COL32(255, 255, 255, 255));
	skin_cell(dl, SKIN_CORNER, ImVec2(p1.x + em * 0.22f - cw, p0.y - em * 0.22f), ImVec2(p1.x + em * 0.22f, p0.y - em * 0.22f + chh), IM_COL32(255, 255, 255, 255), true, false);
	skin_cell(dl, SKIN_CORNER, ImVec2(p0.x - em * 0.22f, p1.y + em * 0.22f - chh), ImVec2(p0.x - em * 0.22f + cw, p1.y + em * 0.22f), IM_COL32(255, 255, 255, 255), false, true);
	skin_cell(dl, SKIN_CORNER, ImVec2(p1.x + em * 0.22f - cw, p1.y + em * 0.22f - chh), ImVec2(p1.x + em * 0.22f, p1.y + em * 0.22f), IM_COL32(255, 255, 255, 255), true, true);
	const float rw2 = em * 2.1f, rh2 = rw2 / 0.92f;   /* rope knot aspect */
	skin_cell(dl, SKIN_ROPE, ImVec2(p1.x - rw2 * 0.72f, p0.y - rh2 * 0.38f), ImVec2(p1.x + rw2 * 0.28f, p0.y + rh2 * 0.62f), IM_COL32(255, 255, 255, 255));
	skin_cell(dl, SKIN_ROPE, ImVec2(p0.x - rw2 * 0.28f, p0.y - rh2 * 0.38f), ImVec2(p0.x + rw2 * 0.72f, p0.y + rh2 * 0.62f), IM_COL32(255, 255, 255, 255), true, false);
	const float bw = em * 3.4f, bh = bw / 1.55f;   /* ribbon aspect */
	skin_cell(dl, SKIN_RIBBON, ImVec2((p0.x + p1.x - bw) * 0.5f, p1.y - bh * 0.42f), ImVec2((p0.x + p1.x + bw) * 0.5f, p1.y + bh * 0.58f), IM_COL32(255, 255, 255, 255));
}
/* v109 fullscreen layout editor state (build_editor below build_osb) */
static bool g_editor_fs;
static int g_editor_sel = -1, g_editor_mode;
static char g_editor_snap_pos[OSB_N][64], g_editor_snap_scale[OSB_N][32];
static void build_editor(void);
static void editor_begin(int mode) {
	g_editor_mode = mode; g_editor_sel = OSB_SQUARE;
	for (int i = 0; i < OSB_N; i++) {
		char k[64]; std::snprintf(k, sizeof k, "osb_pos_%s_%s", osb_touch_mode_name(mode), osb_ctrl_name(i));
		settings_str(k, "", g_editor_snap_pos[i], sizeof g_editor_snap_pos[i]);
		std::snprintf(k, sizeof k, "osb_scale_%s_%s", osb_touch_mode_name(mode), osb_ctrl_name(i));
		settings_str(k, "", g_editor_snap_scale[i], sizeof g_editor_snap_scale[i]);
	}
	settings_set_int("osb_edit", 1); save_settings();
	g_editor_fs = true;
}
static void editor_end(bool save) {
	if (!save) for (int i = 0; i < OSB_N; i++) {   /* Cancel: exact snapshot back (labels/macros/alpha untouched) */
		char k[64]; std::snprintf(k, sizeof k, "osb_pos_%s_%s", osb_touch_mode_name(g_editor_mode), osb_ctrl_name(i));
		settings_set_str(k, g_editor_snap_pos[i]);
		std::snprintf(k, sizeof k, "osb_scale_%s_%s", osb_touch_mode_name(g_editor_mode), osb_ctrl_name(i));
		settings_set_str(k, g_editor_snap_scale[i]);
	}
	settings_set_int("osb_edit", 0); save_settings();
	g_editor_fs = false;
}

/* v146: grup setting collapsible seperti MODS/Free Battle (Nelliel:
 * setting simpel & rapih). Default tertutup; nilai tersimpan tidak
 * disentuh, baris di dalam grup hanya tidak digambar saat tertutup. */
static bool group_open(const char *id, const char *title) {
	static char open_ids[16][32]; static int n_open;
	bool open = false;
	for (int i = 0; i < n_open; i++) if (!std::strcmp(open_ids[i], id)) open = true;
	char header[160], btn[96];
	snprintf(header, sizeof header, "%s", title);
	ui::row(header, nullptr);
	snprintf(btn, sizeof btn, "%s##grp_%s", ui_tr(open ? "game.mods_close" : "game.mods_open"), id);
	if (ImGui::Button(btn)) {
		if (open) { for (int i = 0; i < n_open; i++) if (!std::strcmp(open_ids[i], id)) { std::strcpy(open_ids[i], open_ids[--n_open]); break; } }
		else if (n_open < 16) { std::snprintf(open_ids[n_open++], 32, "%s", id); }
		open = !open;
		fprintf(stderr, "settings ui: group %s %s (v146 collapsible)\n", id, open ? "expanded" : "collapsed");
	}
	return open;
}
static void page_display(void) {
	section_label(ui_tr("sec.display_picture"));
	if (!ui::rows_begin("display")) return;
	ui::row(ui_tr("display.resolution"), ui_tr("display.resolution_help"), note_flt("render_scale", gfx_gpu_render_scale_wanted() * 0.5, ui_tr("mark.next_scene")));
	{	int rs = gfx_gpu_render_scale_wanted(), v = 0;   /* (a pick shows at once: it applies at the game's next scene) */
		static char names[7][16]; const char *labels[7];
		for (int i = 0; i < 7; i++) { std::snprintf(names[i], sizeof names[0], "%g×##rs", g_scale_steps[i] * 0.5); labels[i] = names[i]; if (g_scale_steps[i] == rs) v = i; }
		if (ui::segmented(labels, 7, &v)) gfx_gpu_render_scale_request(g_scale_steps[v]);
		char b[48]; scale_label(b, sizeof b, rs);
		{ FlowRow fl; fl.text(b + 5); ImGui::TextDisabled("%s", b + 5);
		  int mw = scale_for_window();
		  if (mw && mw != rs) { char l[64]; std::snprintf(l, sizeof l, ui_tr("display.match_window"), mw / 2); fl.text(l); if (ImGui::TextLink(l)) gfx_gpu_render_scale_request(mw); } }
	}
	/* (Senran v13) full vs smart scaling, beside the resolution it qualifies: smart keeps effects
	 * and 2D at 1x while the 3D world takes the render scale (render_scale_mode, next scene) */
	ui::row(ui_tr("display.scale_mode"), ui_tr("display.scale_mode_help"),
		note_int("render_scale_mode", render_scale_mode_effective(), ui_tr("mark.next_scene")));
	{	char t0[48], t1[48];
		const char *names[2] = {tr_suf(ui_tr("display.scale_full"), "##rsm", t0, sizeof t0),
		                        tr_suf(ui_tr("display.scale_smart"), "##rsm", t1, sizeof t1)};
		int v = render_scale_mode_effective();
		if (ui::segmented(names, 2, &v)) { settings_set_int("render_scale_mode", v); save_settings(); } }
	ui::row(ui_tr("display.fit"), ui_tr("display.fit_help"), note_s("aspect"));
	{	int am = window_get_aspect();
		const char *names[3] = {ui_tr("aspect.fit"), ui_tr("aspect.stretch"), ui_tr("aspect.fill")};
		if (ui::segmented(names, 3, &am)) window_set_aspect(am);
	}
	ui::row(ui_tr("display.widescreen"), ui_tr(window_aspect_supported() ? "display.widescreen_help" : "display.widescreen_none"), note_s("aspect_ratio"));
	{	static const char *const ids[6] = {"native", "16:10", "3:2", "21:9", "32:9", "window"};
		char cur[16]; settings_str("aspect_ratio", "native", cur, sizeof cur);
		int v = 0; for (int i = 0; i < 6; i++) if (!strcmp(cur, ids[i])) v = i;
		char t0[48], t1[48], t2[48], t3[48], t4[48], t5[48];
		const char *names[6] = {tr_suf(ui_tr("common.off"), "##ar", t0, sizeof t0), tr_suf("16:10", "##ar", t1, sizeof t1),
		                        tr_suf("3:2", "##ar", t2, sizeof t2), tr_suf("21:9", "##ar", t3, sizeof t3),
		                        tr_suf("32:9", "##ar", t4, sizeof t4), tr_suf(ui_tr("display.ar_window"), "##ar", t5, sizeof t5)};
		ImGui::BeginDisabled(!window_aspect_supported());
		if (ui::segmented(names, 6, &v)) { settings_set_str("aspect_ratio", ids[v]); save_settings(); }
		ImGui::EndDisabled();
	}
	if (gfx_gpu_target_scale_supported()) {
		ui::row(ui_tr("display.full_res"), ui_tr("display.full_res_help"), note_int("full_res_world", settings_int("full_res_world", 1)));
		{ bool on = settings_int("full_res_world", 1) != 0; if (ui::toggle("frw", &on)) { settings_set_int("full_res_world", on ? 1 : 0); save_settings(); } }
	}
	if (gfx_gpu_ssao_supported()) {
		ui::row(ui_tr("display.ssao"), ui_tr("display.ssao_help"), note_int("ssao", settings_int("ssao", 1)));
		{ bool on = settings_int("ssao", 1) != 0; if (ui::toggle("ssao", &on)) { settings_set_int("ssao", on ? 1 : 0); save_settings(); } }
		ui::row(ui_tr("display.ssao_strength"), ui_tr("display.ssao_strength_help"), note_flt("ssao_strength", settings_float("ssao_strength", 1.0)));
		{	float st = (float)settings_float("ssao_strength", 1.0) * 100.0f;
			ImGui::BeginDisabled(settings_int("ssao", 1) == 0);
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ui::slider_float("##ssaost", &st, 0.0f, 200.0f, "%.0f%%")) { settings_set_float("ssao_strength", st / 100.0f); save_settings(); }
			ImGui::EndDisabled();
		}
	}
#ifndef __ANDROID__   /* v109: phone is always landscape fullscreen; present mode is launch-fixed (mailbox+2) */
	ui::row(ui_tr("display.fullscreen"), ui_tr("display.fullscreen_help"), note_int("fullscreen", window_get_fullscreen()));
	{ bool fs = window_get_fullscreen() != 0; if (ui::toggle("fs", &fs)) window_set_fullscreen(fs ? 1 : 0); }
	ui::row(ui_tr("display.presentation"), ui_tr("display.presentation_help"), ui_tr("mark.after_restart"));
	{	static const char *const ids[3] = {"vsync", "mailbox", "immediate"};
		char cur[16]; settings_str("present_mode", "", cur, sizeof cur);
		int v = !strcmp(cur, "mailbox") ? 1 : !strcmp(cur, "immediate") ? 2 : 0;
		char t0[48], t1[48], t2[48];
		const char *names[3] = {tr_suf("Vsync", "##pm", t0, sizeof t0), tr_suf("Mailbox", "##pm", t1, sizeof t1),
		                        tr_suf(ui_tr("display.pm_immediate"), "##pm", t2, sizeof t2)};
		if (ui::segmented(names, 3, &v)) { settings_set_str("present_mode", ids[v]); save_settings(); }
	}
	if (!window_get_fullscreen()) {
		ui::row(ui_tr("display.window_size"), ui_tr("display.window_size_help"));
		{ FlowRow fl;
		  for (int n = 1; n <= 4; n++) {
			char l[10]; std::snprintf(l, sizeof l, "%d×##ws", n);
			fl.button(l);
			if (ImGui::Button(l)) window_set_size(n);
		  } }
	}
#endif
	ui::rows_end();
	section_label(ui_tr("sec.display_quality"));
	if (!ui::rows_begin("display-quality")) return;
	{	/* (Senran v13) post_aa is a choice either way: 0 off, 1 FXAA, 2 FXAA Fast (the lighter
		 * pass); a game with verified FSR gets it as a fourth segment */
		int pa = settings_int("post_aa", 1); if (pa < 0) pa = 0; if (pa > 2) pa = 2;
		if (gfx_gpu_fsr_supported()) {
			char cur[8]; std::snprintf(cur, sizeof cur, "%d", settings_int("fsr", 0) ? 0 : pa);
			ui::row(ui_tr("display.aa"), ui_tr("display.aa_fsr_help"), note_str("post_aa", cur));
			int v = settings_int("fsr", 0) ? 3 : pa;
			char t0[48], t1[48], t2[64], t3[64];
			const char *names[4] = {tr_suf(ui_tr("common.off"), "##aam", t0, sizeof t0), tr_suf("FXAA", "##aam", t1, sizeof t1),
			                        tr_suf(ui_tr("display.aa_fast"), "##aam", t2, sizeof t2),
			                        tr_suf(ui_tr("display.aa_fsr"), "##aam", t3, sizeof t3)};
			if (ui::segmented(names, 4, &v)) { settings_set_int("fsr", v == 3); settings_set_int("post_aa", v == 3 ? 0 : v); save_settings(); }
		} else {
			ui::row(ui_tr("display.aa"), ui_tr("display.aa_help"), note_int("post_aa", pa));
			int v = pa;
			char t0[48], t1[48], t2[64];
			const char *names[3] = {tr_suf(ui_tr("common.off"), "##aa", t0, sizeof t0), tr_suf("FXAA", "##aa", t1, sizeof t1),
			                        tr_suf(ui_tr("display.aa_fast"), "##aa", t2, sizeof t2)};
			if (ui::segmented(names, 3, &v)) { settings_set_int("post_aa", v); save_settings(); }
		}
	}
	sharpness_row("##sharp");   /* (Senran v12) 0-5 over "sharpen", shared with the Performance page */
	if (group_open("smart_enhance", "Smart Enhance")) {   /* Senran v42 Smart Enhance: a screen filter fused into post.c's CAS pass (no extra pass).
	     * Toggle + mode presets (Standar/Vivid/Sinematik write the four sliders, Kustom is the
	     * user's own; touching a slider switches to Kustom), all saved, applied at once. */
		ui::row(ui_tr("display.smart_enhance"), ui_tr("display.smart_enhance_help"), note_int("smart_enhance", settings_int("smart_enhance", 0)));
		{ bool on = settings_int("smart_enhance", 0) != 0;
		  if (ui::toggle("smart_enhance", &on)) { settings_set_int("smart_enhance", on ? 1 : 0); save_settings(); } }
		static const float presets[3][4] = { {100,100,100,0}, {132,119,105,2}, {92,110,112,-2} };   /* sat, sharp, contrast, bright % */
		static const char *const keys[4] = { "smart_sat", "smart_sharp", "smart_contrast", "smart_bright" };
		ui::row(ui_tr("display.smart_mode"), ui_tr("display.smart_mode_help"), note_int("smart_mode", settings_int("smart_mode", 0)));
		{ char t0[48], t1[48], t2[48], t3[48];
		  const char *names[4] = { tr_suf(ui_tr("display.smart_standard"), "##sm", t0, sizeof t0),
		                           tr_suf("Vivid", "##sm", t1, sizeof t1),
		                           tr_suf(ui_tr("display.smart_cinematic"), "##sm", t2, sizeof t2),
		                           tr_suf(ui_tr("display.smart_custom"), "##sm", t3, sizeof t3) };
		  int v = settings_int("smart_mode", 0); if (v < 0 || v > 3) v = 0;
		  ImGui::BeginDisabled(settings_int("smart_enhance", 0) == 0);
		  if (ui::segmented(names, 4, &v)) {
			settings_set_int("smart_mode", v);
			if (v < 3) for (int i = 0; i < 4; i++) settings_set_float(keys[i], presets[v][i]);
			save_settings();
		  }
		  ImGui::EndDisabled(); }
		/* v110: four Smart Enhance sliders visible again (Nelliel request;
		 * hidden in v109). Same keys/ranges/defaults as v108: moving one
		 * switches mode to Kustom/Custom (3); preset modes rewrite them;
		 * saved values are read as-is, never reset here. */
		static const struct { const char *label; float lo, hi, def; const char *fmt; } sliders[4] = {
			{ "display.smart_sat", 0, 200, 100, "%.0f%%" }, { "display.smart_sharp", 0, 200, 100, "%.0f%%" },
			{ "display.smart_contrast", 50, 150, 100, "%.0f%%" }, { "display.smart_bright", -50, 50, 0, "%+.0f%%" } };
		for (int i = 0; i < 4; i++) {
			ui::row(ui_tr(sliders[i].label), ui_tr("display.smart_slider_help"), note_flt(keys[i], settings_float(keys[i], sliders[i].def)));
			float v = (float)settings_float(keys[i], sliders[i].def);
			char id[32]; std::snprintf(id, sizeof id, "##%s", keys[i]);
			ImGui::BeginDisabled(settings_int("smart_enhance", 0) == 0);
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ui::slider_float(id, &v, sliders[i].lo, sliders[i].hi, sliders[i].fmt)) {
				settings_set_float(keys[i], v); settings_set_int("smart_mode", 3); save_settings();
			}
			ImGui::EndDisabled();
		}
	}
	ui::row(ui_tr("display.aniso"), ui_tr("display.aniso_help"), note_int("anisotropy", settings_int("anisotropy", DEFAULT_ANISOTROPY)));
	{	static const int an[5] = {1, 2, 4, 8, 16};
		char t0[48], t1[48], t2[48], t3[48], t4[48];
		const char *names[5] = {tr_suf(ui_tr("common.off"), "##af", t0, sizeof t0), tr_suf("2×", "##af", t1, sizeof t1),
		                        tr_suf("4×", "##af", t2, sizeof t2), tr_suf("8×", "##af", t3, sizeof t3), tr_suf("16×", "##af", t4, sizeof t4)};
		int cur = settings_int("anisotropy", DEFAULT_ANISOTROPY), v = 4; for (int i = 0; i < 5; i++) if (an[i] == cur) v = i;
		if (ui::segmented(names, 5, &v)) { settings_set_int("anisotropy", an[v]); save_settings(); }
	}
	{ /* Senran v112: Effects Penuh/Dikurangi/Mati + Shadow Asli/Setengah/Mati
	   * replace the old shadow-edges row (shadow_filter saved value kept,
	   * Maksimal still forces the native 1-tap filter). */
		ui::row(ui_tr("display.effects"), ui_tr("display.effects_help"), note_int("effects_mode", settings_int("effects_mode", 0)));
		char t0[48], t1[48], t2[48];
		const char *names[3] = {tr_suf(ui_tr("display.fx_full"), "##fx", t0, sizeof t0), tr_suf(ui_tr("display.fx_reduced"), "##fx", t1, sizeof t1),
		                        tr_suf(ui_tr("display.fx_off"), "##fx", t2, sizeof t2)};
		int v = settings_int("effects_mode", 0); if (v < 0 || v > 2) v = 0;
		if (ui::segmented(names, 3, &v)) { settings_set_int("effects_mode", v); save_settings(); }
	}
	{
		ui::row(ui_tr("display.shadow_mode"), ui_tr("display.shadow_mode_help"), note_int("shadow_mode", settings_int("shadow_mode", 0)));
		char t0[48], t1[48], t2[48];
		const char *names[3] = {tr_suf(ui_tr("display.sh_native"), "##shm", t0, sizeof t0), tr_suf(ui_tr("display.sh_half"), "##shm", t1, sizeof t1),
		                        tr_suf(ui_tr("display.sh_off"), "##shm", t2, sizeof t2)};
		int v = settings_int("shadow_mode", 0); if (v < 0 || v > 2) v = 0;
		if (ui::segmented(names, 3, &v)) { settings_set_int("shadow_mode", v); save_settings(); }
	}
	{ /* Senran v116: sub-1x 3D layer (UI/HUD/text stays 1x) */
		ui::row(ui_tr("display.sub3d"), ui_tr("display.sub3d_help"), note_int("sub3d_scale", settings_int("sub3d_scale", 0)));
		char t0[48], t1[48], t2[48];
		const char *names[3] = {tr_suf(ui_tr("display.sub3d_off"), "##s3d", t0, sizeof t0), tr_suf(ui_tr("display.sub3d_075"), "##s3d", t1, sizeof t1),
		                        tr_suf(ui_tr("display.sub3d_05"), "##s3d", t2, sizeof t2)};
		int v = settings_int("sub3d_scale", 0); if (v < 0 || v > 2) v = 0;
		if (ui::segmented(names, 3, &v)) { settings_set_int("sub3d_scale", v); save_settings(); }
	}
	ui::rows_end();
}
static void page_performance(void) {
	section_label(ui_tr("sec.perf_hud"));
	if (!ui::rows_begin("perf")) return;
	/* (Senran v12) the HUD's own controls replace the Off/FPS/All segmented (which desynced the
	 * master): every change saves at once and the live preview (build_ui) shows it in this frame */
	if (group_open("hud", "HUD")) {
	ui::row(ui_tr("perf.hud_display"), ui_tr("perf.hud_display_help"), note_int("hud_display", hud_display_on() ? 1 : 0));
	{ bool on = hud_display_on(); if (ui::toggle("hud_display", &on)) set_hud_display(on); }
	ui::row(ui_tr("perf.hud_show"), ui_tr("perf.hud_show_help"));
	{	static const struct { const char *key, *label; } items[7] = {
			{"hud_cpu", "CPU"}, {"hud_gpu", "GPU"}, {"hud_power", nullptr}, {"hud_fps", "FPS"},
			{"hud_graph", nullptr}, {"hud_ram", "RAM"}, {"hud_tmp", "TMP"}};
		const float sp = ImGui::GetStyle().ItemSpacing.x, avail = ImGui::GetContentRegionAvail().x;
		float line_x = 0.0f;
		for (int i = 0; i < 7; i++) {
			const char *label = items[i].label ? items[i].label
				: ui_tr(!std::strcmp(items[i].key, "hud_power") ? "perf.hud_power" : "perf.hud_graph");
			char id[64]; std::snprintf(id, sizeof id, "%s##%s", label, items[i].key);
			const float w = ui::checkbox_plate_width(id) + sp;   /* v114: exact plate width, wrap before overlap */
			if (i && line_x + w <= avail) { ImGui::SameLine(); line_x += w; }
			else line_x = w;
			bool on = hud_opt(items[i].key);
			if (ui::checkbox_plate(id, &on)) { settings_set_int(items[i].key, on ? 1 : 0); save_settings(); }
		} }
	ui::row(ui_tr("perf.hud_layout"), ui_tr("perf.hud_layout_help"), note_int("hud_perf_layout", settings_int("hud_perf_layout", 0)));
	{	char t0[64], t1[64];
		const char *names[2] = {tr_suf(ui_tr("perf.hud_vertical"), "##hudpl", t0, sizeof t0),
		                        tr_suf(ui_tr("perf.hud_horizontal"), "##hudpl", t1, sizeof t1)};
		int v = settings_int("hud_perf_layout", 0) ? 1 : 0;
		if (ui::segmented(names, 2, &v)) { settings_set_int("hud_perf_layout", v); save_settings(); } }
	ui::row(ui_tr("perf.hud_edit_pos"), ui_tr("perf.hud_edit_help"));
	{	const char *el = g_hud_edit ? ui_tr("perf.hud_edit_done") : ui_tr("perf.hud_edit_pos");
		if (ui::plate_button(el, ui::PLATE_BROWN, ui::text, ImVec2(ui::plate_width(el) + ImGui::GetFontSize() * 0.8f, ui::plate_height()))) {
			if (g_hud_edit) hud_edit_end(); else hud_edit_begin();
		} }
	} /* grup HUD */
	ui::rows_end();
	section_label(ui_tr("sec.perf_framegen"));
	if (!ui::rows_begin("perf-framegen")) return;
	if (group_open("perf_advanced", "Performa lanjutan")) {
	sharpness_row("##sharp_perf");
	framegen_row("framegen_perf");   /* (Senran v13) shared with the Display page */
	ui::row(ui_tr("perf.log"), ui_tr("perf.log_help"));
	{	bool on = metrics_perflog_on() != 0;
		if (ui::toggle("perflog", &on)) { metrics_perflog_set(on); settings_set_int("perf_log", on ? 1 : 0); settings_save(); }
		char f[96]; if (on && metrics_perflog_path(f, sizeof f)) { ImGui::PushStyleColor(ImGuiCol_Text, ui::muted); ImGui::TextWrapped(ui_tr("perf.log_writing"), f); ImGui::PopStyleColor(); } }
	/* v146: Cache mapped + anggaran cache texture di Performa lanjutan
	 * in-game (launcher tetap, key/nilai tersimpan sama) */
	ui::row("Cache mapped", nullptr, note_int("mapped_cache", settings_int("mapped_cache", mapped_cache_default())));
	{ bool on = settings_int("mapped_cache", mapped_cache_default()) != 0;
	  if (ui::toggle("mapped_cache", &on)) { settings_set_int("mapped_cache", on ? 1 : 0); save_settings();
		fprintf(stderr, "settings: mapped_cache=%d (v146 in-game live)\n", on); } }
	ui::row("Anggaran cache texture", nullptr, note_int("texture_budget_mb", settings_int("texture_budget_mb", 512)));
	{ static const int budgets[6] = {160, 224, 256, 320, 384, 512};
	  char t0[16],t1[16],t2[16],t3[16],t4[16],t5[16];
	  const char *names[6] = {tr_suf("160 MB","##txb",t0,sizeof t0),tr_suf("224 MB","##txb",t1,sizeof t1),
		tr_suf("256 MB","##txb",t2,sizeof t2),tr_suf("320 MB","##txb",t3,sizeof t3),
		tr_suf("384 MB","##txb",t4,sizeof t4),tr_suf("512 MB","##txb",t5,sizeof t5)};
	  int cur = settings_int("texture_budget_mb", 512), v = 5;   /* v156: default 512 = indeks terakhir budgets[] */
	  for (int i = 0; i < 6; i++) if (budgets[i] == cur) v = i;
	  if (ui::segmented(names, 6, &v)) { settings_set_int("texture_budget_mb", budgets[v]); save_settings();
		fprintf(stderr, "settings: texture_budget_mb=%d (v156 in-game)\n", budgets[v]); } }
	ui::row(ui_tr("perf.diag_hitch"), ui_tr("perf.diag_hitch_help"), note_int("diag_hitch", settings_int("diag_hitch", 0)));
	{ bool on = settings_int("diag_hitch", 0) != 0;
	  if (ui::toggle("diag_hitch", &on)) { settings_set_int("diag_hitch", on ? 1 : 0); save_settings(); } }
	} /* grup performa lanjutan */
	ui::rows_end();
}

/* v117 MODS list (Game page, after Cheats); v122: on/off toggles here.
 * A toggle writes/removes <fs>/repatch/<mod>.off -- the same marker the
 * launcher uses -- and repatch.h checks it per entry/file read, so it
 * applies at the next mission load without a restart (the entry map was
 * built for every installed mod, on or off). Import/reorder/delete stay
 * in the launcher (TAMPILAN > MODS after Cheat), from the next Play.
 * The list rescans twice a second so launcher-side state stays honest. */
struct ModRow {
	std::string folder, label; bool on;
	std::vector<int> chars; int group, primary;
};
/* v185 hierarki MODS Nelliel (mods_classify.h, cermin
 * ModStore.java): MODS Buka/Tutup default tertutup ->
 * Umum/Karakter/Kostum/Lainnya Buka/Tutup -> Karakter per
 * karakter Buka/Tutup -> daftar mod. Satu mod satu grup,
 * on/off + prioritas global tidak berubah. Ikaruga selalu
 * ada di Karakter untuk pilihan badan Miyabi. */
static const char *const MOD_CHAR_NAMES[25] = {
	"Asuka", "Ikaruga", "Katsuragi", "Yagyu", "Hibari",
	"Homura", "Yomi", "Hikage", "Mirai", "Haruka",
	"Yumi", "Murakumo", "Yozakura", "Shiki", "Minori",
	"Miyabi", "Murasaki", "Imu", "Ryobi", "Ryona",
	"Jasmine", "Ryoki", "Renka", "Hanabi", "Kafuru",
};
static void mod_paths_walk(const std::string &base, const std::string &rel,
                           std::vector<std::string> &out, int depth,
                           int &budget) {
	if (depth > 8 || budget <= 0) return;
	std::string dir = rel.empty() ? base : base + "/" + rel;
	DIR *d = opendir(dir.c_str());
	if (!d) return;
	while (dirent *e = readdir(d)) {
		if (budget-- <= 0) break;
		const char *n = e->d_name;
		if (n[0] == '.' && strcmp(n, ".senran-mod.json")) continue;
		std::string r = rel.empty() ? n : rel + "/" + n;
		struct stat st;
		if (stat((base + "/" + r).c_str(), &st)) continue;
		if (S_ISDIR(st.st_mode)) mod_paths_walk(base, r, out, depth + 1, budget);
		else out.push_back(r);
	}
	closedir(d);
}
static ModsClassification mod_classify_dir(const std::string &moddir) {
	int manifest_char = -2;
	bool runtime_patch = false, context_overlay = false;
	char mp[1200]; snprintf(mp, sizeof mp, "%s/mod.json", moddir.c_str());
	if (FILE *f = fopen(mp, "rb")) {
		char buf[65536]; size_t k = fread(buf, 1, sizeof buf - 1, f);
		fclose(f); buf[k] = 0;
		runtime_patch = strstr(buf, "\"runtime_patch\"") != nullptr;
		context_overlay = strstr(buf, "\"context_overlay\"") != nullptr;
		if (const char *q = strstr(buf, "\"character\"")) {
			q = strchr(q + 11, '"');
			if (q) { const char *e2 = strchr(q + 1, '"');
				if (e2 && e2 > q + 1 && e2 - q < 40) {
					std::string v(q + 1, e2);
					for (int i = 0; i < 25; i++)
						if (!strcasecmp(v.c_str(), MOD_CHAR_NAMES[i]))
							manifest_char = i;
					if (manifest_char < 0) {
						char *end = nullptr;
						long id = strtol(v.c_str(), &end, 10);
						if (end && !*end && id >= 0 && id < 25)
							manifest_char = (int)id;
					}
				} }
		}
	}
	std::vector<std::string> paths;
	int budget = 20000;
	mod_paths_walk(moddir, "", paths, 0, budget);
	return mods_classify(paths, manifest_char, runtime_patch,
	                     context_overlay);
}
static const std::vector<ModRow> &mods_list_cached() {
	static std::vector<ModRow> rows;
	static double scanned_at = -1;
	const double now = ImGui::GetTime();
	if (scanned_at >= 0 && now - scanned_at < 0.5) return rows;
	scanned_at = now;
	rows.clear();
	const char *root = getenv("RECOMP_FS") ? getenv("RECOMP_FS") : "fs";
	char dir[1024]; snprintf(dir, sizeof dir, "%s/repatch", root);
	std::vector<std::string> names;
	if (DIR *d = opendir(dir)) {
		while (dirent *e = readdir(d)) {
			const char *n = e->d_name;
			if (n[0] == '.' || !strcmp(n, "00-update")) continue;
			/* v143: overlay Free Battle (005 + sisa renumber
			 * 010/020-freebattle ber-freebattle.json) bukan mod
			 * pengguna; jangan tampil 3 entri di MODS in-game. */
			{ const size_t nl = strlen(n);
			  if (nl >= 11 && !strcmp(n + nl - 11, "-freebattle")) {
				char fp[1200]; snprintf(fp, sizeof fp, "%s/%s/freebattle.json", dir, n);
				struct stat fst;
				if (!stat(fp, &fst) && S_ISREG(fst.st_mode)) continue;
			  } }
			char p[1200]; snprintf(p, sizeof p, "%s/%s", dir, n);
			struct stat st;
			if (!stat(p, &st) && S_ISDIR(st.st_mode)) names.push_back(n);
		}
		closedir(d);
	}
	std::sort(names.begin(), names.end());
	for (const std::string &n : names) {
		char p[1200]; snprintf(p, sizeof p, "%s/%s.off", dir, n.c_str());
		struct stat st; bool on = stat(p, &st) != 0;
		/* display name from mod.json "name" when present, else the slug */
		std::string label = n;
		if (n.size() > 4 && isdigit((unsigned char)n[0]) && isdigit((unsigned char)n[1])
		    && isdigit((unsigned char)n[2]) && n[3] == '-') label = n.substr(4);
		char mp[1200]; snprintf(mp, sizeof mp, "%s/%s/mod.json", dir, n.c_str());
		if (FILE *f = fopen(mp, "rb")) {
			char buf[8192]; size_t k = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[k] = 0;
			if (const char *q = strstr(buf, "\"name\"")) {
				q = strchr(q + 6, '"');
				if (q) { const char *e2 = strchr(q + 1, '"');
					if (e2 && e2 > q + 1 && e2 - q < 80) label.assign(q + 1, e2); }
			}
		}
		char md[1200]; snprintf(md, sizeof md, "%s/%s", dir, n.c_str());
		ModsClassification cl = mod_classify_dir(md);
		rows.push_back({n, label, on, cl.chars, cl.group, cl.primary});
	}
	return rows;
}
static bool mods_update_on() {
	const char *root = getenv("RECOMP_FS") ? getenv("RECOMP_FS") : "fs";
	char p[1200]; struct stat st;
	snprintf(p, sizeof p, "%s/repatch/00-update", root);
	if (stat(p, &st) || !S_ISDIR(st.st_mode)) return false;
	snprintf(p, sizeof p, "%s/repatch/00-update.off", root);
	return stat(p, &st) != 0;
}
static void mods_set_on(const ModRow &m, bool on) {
	const char *root = getenv("RECOMP_FS") ? getenv("RECOMP_FS") : "fs";
	char p[1200]; snprintf(p, sizeof p, "%s/repatch/%s.off", root, m.folder.c_str());
	int ok;
	if (on) ok = remove(p) == 0;
	else { FILE *f = fopen(p, "wb"); ok = f != nullptr; if (f) fclose(f); }
	fprintf(stderr, "mods ui: \"%s\" -> %s (.off %s%s; applies at next mission load / file re-read)\n",
	        m.folder.c_str(), on ? "ON" : "OFF", on ? "removed" : "written", ok ? "" : ", FAILED");
}
static bool mods_update_present() {
	const char *root = getenv("RECOMP_FS") ? getenv("RECOMP_FS") : "fs";
	char p[1200]; struct stat st;
	snprintf(p, sizeof p, "%s/repatch/00-update", root);
	return !stat(p, &st) && S_ISDIR(st.st_mode);
}
/* FREE BATTLE in-game (Nelliel: menu Dojo "Nirkabel Lokal" dijadikan Free Battle):
 * panel di Game page + terbuka sendiri saat Ui/net_lobby.cat terbaca (build_closed).
 * Terapkan menulis overlay 005-freebattle yang sama dengan launcher (freebattle.h,
 * port FreeBattleStore.java); repatch.h memasang slot dinamis arcade + semua
 * placement arena sejak start dan membaca file segar per serve, jadi pilihan
 * berlaku pada load misi berikutnya tanpa restart/Main ulang -- misi yang sudah
 * ter-load tidak berubah. Masuknya tetap Girl's Heart karakter pilihan misi 1
 * (arena-nya); wireless sendiri tidak diubah jadi mode battle (lobby jaringan
 * game tidak bisa dipaksa jadi misi tanpa hook scene yang belum terbukti). */
static const char *fb_fs_root(void) { const char *r = getenv("RECOMP_FS"); return r ? r : "fs"; }
/* Bukti sumber save di log (metadata saja, tanpa isi): Free Battle
 * selalu memakai fs/savedata0 terbaru yang sudah dimuat game --
 * kostum/aksesori/rambut dressing room ikut dari save in-memory itu,
 * panel tidak menulis/meresetnya, backup lama tidak dipulihkan. */
static void fb_log_save_source(const char *where) {
	FbSaveSource src; fb_save_source_info(fb_fs_root(), &src);
	fprintf(stderr, "freebattle save-source: %s source=fs/savedata0 present=%d files=%d bytes=%lld newest-mtime=%lld backup-present=%d backup-used-as-source=0 restore=0 prompt=0 (save terbaru dipakai, backup lama diabaikan)\n",
	        where, src.present, src.files, src.bytes, src.newest_mtime,
	        src.backup_present);
}
static bool freebattle_apply_ui(int player, int enemy, int stage, bool isolate,
                                char *status, size_t statusn) {
	char err[256] = "";
	FbResult r = {};
	FbConfig before; fb_current(fb_fs_root(), &before);
	bool dedupe = before.present && before.enabled &&
	              before.player == player && before.enemy == enemy &&
	              before.stage == stage;
	if (dedupe) {
		char p[1200]; struct stat st;
		snprintf(p, sizeof p, "%s/repatch/005-freebattle/Binary/Mission/arcade.bin", fb_fs_root());
		dedupe = !stat(p, &st) && S_ISREG(st.st_mode) && st.st_size > 0;
		snprintf(p, sizeof p, "%s/repatch/005-freebattle/Placement/pl05/ac000.cat", fb_fs_root());
		dedupe = dedupe && !stat(p, &st) && S_ISREG(st.st_mode) && st.st_size > 0;
	}
	if (dedupe) {
		fprintf(stderr, "freebattle ui: apply dedupe player=%s enemy=%s stage=bg%d (v175 overlay identik, nol tulis ulang)\n",
		        fb_char_names[player], fb_char_names[enemy], stage);
	} else if (fb_apply(fb_fs_root(), player, enemy, stage, &r, err, sizeof err)) {
		fprintf(stderr, "freebattle ui: apply FAILED player=%s enemy=%s stage=bg%d: %s\n",
		        fb_char_names[player], fb_char_names[enemy], stage, err);
		snprintf(status, statusn, ui_tr("game.freebattle_failed"), err);
		return false;
	}
	if (!dedupe) fprintf(stderr, "freebattle ui: applied player=%s (pl%d) enemy=%s (pl%d, was pl%d) "
	        "stage=bg%d (was bg%d) arena=arcade mission %d placement=%s "
	        "overlay=005-freebattle (%ld+%ld bytes, same size; applies at next mission load, no restart)\n",
	        fb_char_names[player], player, fb_char_names[enemy], enemy, r.old_enemy,
	        stage, r.old_stage, r.mission, r.placement_path, r.arcade_bytes, r.placement_bytes);
	if (!dedupe) fprintf(stderr, "freebattle mobs: suppressed %d zako spawn record(s) (placement leaf1 -> empty leaf size96 + records zeroed; true 1vs1 player vs boss only, v143)\n",
	        r.mobs_suppressed);
	fb_log_save_source("Mulai");
	if (isolate) {
		char berr[256] = "";
		const int made = fb_backup_save_if_none(fb_fs_root(), berr, sizeof berr);
		fprintf(stderr, "freebattle ui: save isolation safety-copy made=%d%s%s (salinan pengaman saja, tidak pernah dipulihkan otomatis; sumber tetap savedata0 terbaru)\n",
		        made, made < 0 ? " FAILED: " : "", made < 0 ? berr : "");
		if (made < 0) {   /* sesi belum mulai: counter tidak naik, serve tetap tergate */
			fprintf(stderr, "freebattle ui: Mulai ditolak (save isolation backup failed, v175 tanpa disable/rescan)\n");
			snprintf(status, statusn, ui_tr("game.freebattle_failed"), berr);
			return false;
		}
	}
	char v[16];
	snprintf(v, sizeof v, "%d", player); settings_set_own("freebattle_player", v);
	snprintf(v, sizeof v, "%d", enemy); settings_set_own("freebattle_enemy", v);
	snprintf(v, sizeof v, "%d", stage); settings_set_own("freebattle_stage", v);
	/* v131: HP/SP penuh ikut toggle panel (default nyala = v129/v130);
	 * freebattle_active = panel diterapkan (preferensi saja); sesi Mulai yang mengaktifkan hook (v153). */
	const int hpsp_full = settings_int("freebattle_hpsp_full", 1) != 0;
	settings_set_own("freebattle_active", "1");
	settings_set_own("freebattle_fullmax", hpsp_full ? "1" : "0");
	save_settings();
	fprintf(stderr, "freebattle ui: hp/sp full %s (toggle panel, default ON)\n",
	        hpsp_full ? "ON" : "OFF (normal HP/SP)");
	/* v132: level/stat maks + Practice dibaca hook spawn/init per misi */
	{
		static const char *const ai_names[] = {"Diam", "Pasif", "Normal", "Agresif", "Maks"};
		const int lm = settings_int("freebattle_level_max", 1);
		const int ai = settings_int("freebattle_ai", 2);
		fprintf(stderr, "freebattle ui: level/stat max %s, practice %s ai=%s(%d) "
		        "(berlaku load misi berikutnya; log freebattle level:/practice ai: membuktikan)\n",
		        lm == 2 ? "player+enemy" : lm == 1 ? "player" : "off (normal)",
		        settings_int("freebattle_practice", 0) ? "ON" : "OFF",
		        ai_names[ai < 0 ? 0 : ai > 4 ? 4 : ai], ai);
	}
	snprintf(status, statusn, ui_tr("game.freebattle_on"),
	         fb_char_names[player], fb_char_names[enemy], stage, fb_char_names[player]);
	return true;
}
/* v139: Free Battle collapsible seperti grup MODS (Nelliel: setting Game
 * tidak penuh) -- default TERTUTUP, header FREE BATTLE + ringkasan ON/OFF
 * selalu terlihat; Buka/Tutup menampilkan/menyembunyikan semua baris di
 * bawahnya apa adanya. Wireless Local lobby membuka panel ini juga
 * (handler net_lobby di bawah menyetel true sebelum open_page). */
static bool g_fb_panel_open;   /* default false = tertutup */
static bool g_fb_from_wireless;   /* v147: panel dibuka dari Nirkabel Lokal = mode CPU sendiri */
static bool g_fb_from_shortcut;   /* launcher FREE BATTLE: panel dibuka intent sekali jalan */
static bool g_fb_preload;   /* panel preload: boot di belakang, Continue ditahan sampai Mulai, Kembali = quit ke launcher */
static bool g_fb_mode_ui;   /* v150: UI mode Free Battle sendiri, bukan halaman setting */
/* Avatar daftar karakter (permintaan Nelliel 2026-12-20, referensi daftar
 * Karakter Ruang Ganti): ikon chibi dui_tex_mini_plNN dari Ui/chr_icon.cat
 * data impor pengguna sendiri, didekode saat runtime (fb_avatar.h) ke satu
 * custom rect font atlas seperti skin/touch icons -- tidak ada aset game
 * di APK. Sumber mengikuti serve game: mod ON pertama yang punya file itu
 * (mis. Miyabi mengganti ikon pl01), selain itu base Chunk; 00-update
 * dilewati (Ui/ base-coherent v169). Sidik sumber dicek 2 dtk sekali saat
 * panel terbuka; toggle/ganti mod memuat ulang (maks 4x per proses, rect
 * lama tertinggal di atlas). Gagal semua = inisial dalam lingkaran, layout
 * sama persis, panel tidak bergeser. */
static ImFontAtlasRectId g_fb_avatar_rect = ImFontAtlasRectId_Invalid;
static unsigned g_fb_avatar_mask;
static float g_fb_avatar_box[FB_CHAR_N][4];
static unsigned g_fb_avatar_key;
static int g_fb_avatar_state;   /* 0 belum, 1 ok, 2 gagal (coba lagi berkala) */
static int g_fb_avatar_reloads;
static double g_fb_avatar_checked = -10;
static void fb_avatar_ensure(void) {
	const double now = ImGui::GetTime();
	if (now - g_fb_avatar_checked < 2.0) return;
	g_fb_avatar_checked = now;
	const unsigned key = fb_avatar_source_key(fb_fs_root());
	if (g_fb_avatar_state == 1 && key == g_fb_avatar_key) return;
	if (g_fb_avatar_state == 1 && g_fb_avatar_reloads >= 4) return;
	FbAvatarAtlas at;
	if (fb_avatar_load(fb_fs_root(), &at)) {
		if (g_fb_avatar_state != 2)
			fprintf(stderr, "freebattle avatar: Ui/chr_icon.cat tidak bisa dimuat dari data impor/mod, daftar karakter pakai inisial (layout sama)\n");
		g_fb_avatar_state = 2;
		return;
	}
	ImFontAtlas *atlas = ImGui::GetIO().Fonts;
	ImFontAtlasRect r;
	const ImFontAtlasRectId rect = atlas->AddCustomRect(FB_AV_W, FB_AV_H, &r);
	if (rect == ImFontAtlasRectId_Invalid) {
		fprintf(stderr, "freebattle avatar: font atlas menolak rect %dx%d dari %s, daftar karakter pakai inisial\n",
		        FB_AV_W, FB_AV_H, at.source);
		free(at.rgba);
		g_fb_avatar_state = 2;
		return;
	}
	ImTextureData *tex = atlas->TexData;
	ImFontAtlasTextureBlockConvert(at.rgba, ImTextureFormat_RGBA32, FB_AV_W * 4,
	                               (unsigned char *)tex->GetPixelsAt(r.x, r.y),
	                               tex->Format, tex->GetPitch(), FB_AV_W, FB_AV_H);
	free(at.rgba);
	g_fb_avatar_rect = rect;
	g_fb_avatar_mask = at.loaded_mask;
	memcpy(g_fb_avatar_box, at.box, sizeof g_fb_avatar_box);
	if (g_fb_avatar_state == 1) g_fb_avatar_reloads++;
	g_fb_avatar_state = 1;
	g_fb_avatar_key = key;
	int filled = 0;
	for (int i = 0; i < FB_CHAR_N; i++) if (at.loaded_mask & (1u << i)) filled++;
	fprintf(stderr, "freebattle avatar: %d/%d ikon karakter dimuat dari %s Ui/chr_icon.cat (runtime data pengguna, reload %d)\n",
	        filled, 26, at.source   /* roster 0..24+Sayuri27 v171 */, g_fb_avatar_reloads);
}
/* gambar avatar id memenuhi slot (bbox alpha, aspek utuh, tengah);
 * false = tidak ada ikon, pemanggil menggambar inisial. */
static bool fb_avatar_draw(ImDrawList *dl, int id, ImVec2 slot, float slot_w, float slot_h) {
	if (g_fb_avatar_rect == ImFontAtlasRectId_Invalid
	    || !(g_fb_avatar_mask & (1u << id))) return false;
	ImFontAtlas *atlas = ImGui::GetIO().Fonts;
	ImFontAtlasRect r;
	if (!atlas->GetCustomRect(g_fb_avatar_rect, &r)) return false;
	const float *b = g_fb_avatar_box[id];
	const float cw = (r.uv1.x - r.uv0.x) / FB_AV_COLS;
	const float ch = (r.uv1.y - r.uv0.y) / FB_AV_ROWS;
	const ImVec2 uv0(r.uv0.x + ((id % FB_AV_COLS) + b[0]) * cw,
	                 r.uv0.y + ((id / FB_AV_COLS) + b[1]) * ch);
	const ImVec2 uv1(r.uv0.x + ((id % FB_AV_COLS) + b[2]) * cw,
	                 r.uv0.y + ((id / FB_AV_COLS) + b[3]) * ch);
	const float aspect = (b[2] - b[0]) / (b[3] - b[1] > 0.01f ? b[3] - b[1] : 0.01f);
	float dw = slot_w, dh = dw / aspect;
	if (dh > slot_h) { dh = slot_h; dw = dh * aspect; }
	const ImVec2 p0(slot.x + (slot_w - dw) * 0.5f, slot.y + (slot_h - dh) * 0.5f);
	dl->AddImage(atlas->TexRef, p0, ImVec2(p0.x + dw, p0.y + dh), uv0, uv1,
	             IM_COL32(255, 255, 255, 255));
	return true;
}
static void freebattle_rows(void) {
	static bool loaded = false, isolate = true, hpsp_full = true;   /* v131 default nyala */
	static bool practice = false;   /* v132 Practice AI musuh, default mati */
	static int level_max = 1, practice_ai = 2;   /* v132: 1=pemain maks, AI 2=Normal */
	static int player = 1, enemy = 15, stage = 12;   /* Ikaruga vs Miyabi bg12 (default launcher) */
	static char status[512] = "";
	static FbConfig cur; static double scanned_at = -1;
	const double now = ImGui::GetTime();
	if (!loaded) {
		loaded = true;
		fb_current(fb_fs_root(), &cur);
		if (settings_has("freebattle_player") && settings_has("freebattle_enemy") &&
		    settings_has("freebattle_stage")) {
			/* v175 snapshot panel menang atas overlay lama. */
			player = settings_int("freebattle_player", 1);
			enemy = settings_int("freebattle_enemy", 15);
			stage = settings_int("freebattle_stage", 12);
			if (!fb_char_ok(player)) player = 1;
			if (!fb_char_ok(enemy)) enemy = 15;
			if (!fb_stage_ok(stage)) stage = 12;
		} else if (cur.present && fb_char_ok(cur.player) && fb_char_ok(cur.enemy) && fb_stage_ok(cur.stage)) {
			player = cur.player; enemy = cur.enemy; stage = cur.stage;
		} else {
			player = 1; enemy = 15; stage = 12;
		}
		isolate = settings_int("freebattle_isolate_ingame", 1) != 0;
		hpsp_full = settings_int("freebattle_hpsp_full", 1) != 0;
		practice = settings_int("freebattle_practice", 0) != 0;
		level_max = settings_int("freebattle_level_max", 1);
		if (level_max < 0 || level_max > 2) level_max = 1;
		practice_ai = settings_int("freebattle_ai", 2);
		if (practice_ai < 0 || practice_ai > 4) practice_ai = 2;
		scanned_at = now;
	} else if (now - scanned_at >= 0.5) {   /* toggle via MODS list tetap jujur */
		scanned_at = now;
		fb_current(fb_fs_root(), &cur);
	}
	auto save_pending = [&]() {
		char v[16];
		snprintf(v, sizeof v, "%d", player); settings_set_own("freebattle_player", v);
		snprintf(v, sizeof v, "%d", enemy); settings_set_own("freebattle_enemy", v);
		snprintf(v, sizeof v, "%d", stage); settings_set_own("freebattle_stage", v);
		save_settings();
	};
	auto selector_changed = [&]() {
		/* v175: panel hanya snapshot setting. Menulis overlay
		 * tiap ganti pilihan memicu fingerprint/rescan di tengah
		 * load scene11 (log v174) dan membuat Free Battle beda
		 * dari mod lain yang aman diubah in-game. fb_apply hanya
		 * sekali saat Mulai diterima, sebelum transisi battle. */
		save_pending();   /* intent ON/OFF/pending tidak diubah selector */
		snprintf(status, sizeof status,
		         "Pilihan disimpan: %s vs %s, bg%d. Overlay ditulis sekali saat Mulai.",
		         fb_char_names[player], fb_char_names[enemy], stage);
		fprintf(stderr, "freebattle ui: selector snapshot player=%s enemy=%s stage=bg%d (v175 tanpa tulis overlay/rescan; apply sekali saat Mulai)\n",
		        fb_char_names[player], fb_char_names[enemy], stage);
	};
	{   /* v139 header collapsible seperti grup MODS: ringkasan ON/OFF
	     * (pemain vs musuh saat nyala) + tombol Buka/Tutup; tertutup =
	     * baris-baris di bawah tidak digambar, setting tidak berubah. */
		char header[192], hbtn[96];
		if (settings_int("freebattle_active", 1) && !fb_session_pending_off()) {
			const int hp = player, he = enemy, hs = stage;
			snprintf(header, sizeof header, "%s (%s: %s vs %s, %s)",
			         ui_tr("game.freebattle"), ui_tr("game.mods_on"),
			         fb_char_names[hp], fb_char_names[he], fb_stage_name(hs));
		} else {
			snprintf(header, sizeof header, "%s (%s)",
			         ui_tr("game.freebattle"), ui_tr("game.mods_off"));
		}
		ui::row(header, ui_tr("game.freebattle_help"));
		snprintf(hbtn, sizeof hbtn, "%s##freebattle_panel",
		         ui_tr(g_fb_panel_open ? "game.mods_close" : "game.mods_open"));
		if (ImGui::Button(hbtn)) {
			g_fb_panel_open = !g_fb_panel_open;
			fprintf(stderr, "freebattle ui: panel %s (collapsible v139 like MODS)\n",
			        g_fb_panel_open ? "expanded" : "collapsed");
		}
		if (!g_fb_panel_open) return;
	}
	{
		bool on = settings_int("freebattle_active", 1) && !fb_session_pending_off();
		if (ui::toggle("freebattle_on", &on)) {
			if (on) {
				/* v175 ON = snapshot + marker; overlay ditulis saat Mulai. */
				char err[256] = "";
				if (fb_enable_marker(fb_fs_root(), err, sizeof err)) {
					fprintf(stderr, "freebattle ui: enable marker FAILED: %s\n", err);
					snprintf(status, sizeof status, ui_tr("game.freebattle_failed"), err);
					fb_current(fb_fs_root(), &cur);
					goto fb_toggle_done;
				}
				fb_session_set_pending_off(0);
				save_pending();
				settings_set_own("freebattle_active", "1");
				settings_set_own("freebattle_fullmax", hpsp_full ? "1" : "0");
				save_settings();
				snprintf(status, sizeof status,
				         "NYALA: %s vs %s, bg%d. Tekan Mulai Free Battle.",
				         fb_char_names[player], fb_char_names[enemy], stage);
				fprintf(stderr, "freebattle ui: ON snapshot player=%s enemy=%s stage=bg%d (v175 overlay ditulis sekali saat Mulai, tanpa rescan panel)\n",
				        fb_char_names[player], fb_char_names[enemy], stage);
			} else if (fb_session_active()) {
				/* Battle berjalan tidak diubah di tengah load. */
				fb_session_set_pending_off(1);
				settings_set_own("freebattle_pending_off", "1");
				save_settings();
				snprintf(status, sizeof status, "%s",
				         "OFF sesudah keluar battle (menang/kalah/pause-batal), bukan langsung sekarang.");
				fprintf(stderr, "freebattle ui: OFF pending generation=%d (v175 sesi berjalan utuh, final sesudah exit/pause-abort)\n",
				        fb_session_generation());
			} else {
				char err[256] = "";
				if (fb_disable(fb_fs_root(), err, sizeof err)) {
					fprintf(stderr, "freebattle ui: disable FAILED: %s\n", err);
					snprintf(status, sizeof status, ui_tr("game.freebattle_failed"), err);
				} else {
					fb_session_set_pending_off(0);
					settings_set_own("freebattle_pending_off", "0");
					settings_set_own("freebattle_active", "0");
					settings_set_own("freebattle_fullmax", "0"); save_settings();
					fprintf(stderr, "freebattle ui: disabled langsung (.off written, intercept/dynamic serve original, tanpa restart; v175)\n");
					snprintf(status, sizeof status, "%s",
					         "MATI langsung: menu Nirkabel asli, Free Battle tidak intercept.");
				}
			}
			fb_toggle_done:
			fb_current(fb_fs_root(), &cur);
		} else if (fb_session_pending_off()) {
			snprintf(status, sizeof status, "%s",
			         "OFF sesudah keluar battle (menang/kalah/pause-batal).");
		}
	}
	if (g_fb_preload) {
		/* Slot save panel preload (default terbaru dari launcher
		 * lewat env, bisa diganti sampai Mulai: Continue ditahan
		 * di title, dialog load belum dijawab, jadi pilihan ini
		 * selalu yang dimuat sesudah Mulai. Terkunci hanya bila
		 * load terbukti/Dojo siap lebih dulu (jalur manual) --
		 * labelnya jelas, combo dimatikan. */
		static FbSaveSlot slots[FB_SAVE_SLOT_MAX];
		static int nslots = -1;
		static double slots_at = -10;
		if (nslots < 0 || now - slots_at >= 2.0) {
			slots_at = now;
			nslots = fb_save_slots(fb_fs_root(), slots,
			                       FB_SAVE_SLOT_MAX);
			{ static char logged_slots[1024];
			  char sig[1024] = ""; size_t off = 0;
			  for (int i = 0; i < nslots && off < sizeof sig - 40; i++)
				off += (size_t)snprintf(sig + off, sizeof sig - off,
					"%s%d@%s", i ? "," : "", slots[i].id, slots[i].date);
			  if (strcmp(logged_slots, sig)) {
				snprintf(logged_slots, sizeof logged_slots, "%s", sig);
				fprintf(stderr, "freebattle preload: slot loadable terbaru-dulu [%s] default=%d (v185 savedataNNN.dat wajib, System Save Data tersingkir)\n",
				        sig, nslots > 0 ? slots[0].id : -1);
			  } }
			int sel = fb_selected_save_slot();
			bool found = false;
			for (int i = 0; i < nslots; i++)
				if (slots[i].id == sel) found = true;
			if (!found && nslots > 0) {
				fb_set_selected_save_slot(slots[0].id);
				char v[16];
				snprintf(v, sizeof v, "%d", slots[0].id);
				settings_set_own("freebattle_save_slot", v);
				save_settings();
				fprintf(stderr, "freebattle preload: slot save default terbaru slot=%d tanggal=%s (pilihan env %d tidak ada di daftar, %d slot)\n",
				        slots[0].id, slots[0].date, sel, nslots);
			}
		}
		const int sel = fb_selected_save_slot();
		const bool locked = fb_load_verified() ||
			fb_shortcut_state() == FB_SHORTCUT_READY;
		ui::row("Save", locked
		        ? "Save sudah dimuat, slot terkunci untuk battle ini."
		        : "Save dimuat sesudah Mulai. Slot bisa diganti sampai Mulai; kostum/aksesori/rambut dressing room slot itu ikut.");
		if (nslots <= 0) {
			ImGui::TextWrapped("%s", "Tidak ada save — Mulai akan minta lanjut manual.");
		} else if (locked) {
			char line[256] = "Slot terkunci";
			for (int i = 0; i < nslots; i++)
				if (slots[i].id == sel)
					snprintf(line, sizeof line,
					         "Slot %d · %s%s%s (terkunci, sudah dimuat)",
					         slots[i].id, slots[i].date,
					         slots[i].title[0] ? " · " : "",
					         slots[i].title);
			ImGui::TextWrapped("%s", line);
		} else {
			char cur_label[256] = "Pilih slot save";
			for (int i = 0; i < nslots; i++)
				if (slots[i].id == sel)
					snprintf(cur_label, sizeof cur_label,
					         "Slot %d · %s%s%s", slots[i].id,
					         slots[i].date,
					         slots[i].title[0] ? " · " : "",
					         slots[i].title);
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ImGui::BeginCombo("##freebattle_save_slot", cur_label)) {
				{ ImGuiWindow *popup = ImGui::GetCurrentWindow();
				  menu_touch_scroll(&popup, &popup, 1); }
				for (int i = 0; i < nslots; i++) {
					char label[320];
					snprintf(label, sizeof label,
					         "Slot %d · %s%s%s%s%s##fbslot%d",
					         slots[i].id, slots[i].date,
					         slots[i].title[0] ? "\n" : "",
					         slots[i].title,
					         slots[i].sub[0] ? " · " : "",
					         slots[i].sub, slots[i].id);
					if (ImGui::Selectable(label, sel == slots[i].id)) {
						fb_set_selected_save_slot(slots[i].id);
						char v[16];
						snprintf(v, sizeof v, "%d", slots[i].id);
						settings_set_own("freebattle_save_slot", v);
						save_settings();
						snprintf(status, sizeof status,
						         "Slot save %d dipilih (%s). Dimuat sesudah Mulai.",
						         slots[i].id, slots[i].date);
						fprintf(stderr, "freebattle preload: slot save dipilih slot=%d tanggal=%s (berlaku, Continue masih ditahan)\n",
						        slots[i].id, slots[i].date);
					}
					if (sel == slots[i].id)
						ImGui::SetItemDefaultFocus();
				}
				ImGui::EndCombo();
			}
		}
	}
	/* v129 grid karakter 5 kolom untuk Karakter dan Musuh; avatar chibi
	 * di kiri nama seperti daftar Karakter Ruang Ganti (referensi
	 * Nelliel 2026-12-20). Panel/jendela tidak berubah ukuran/posisi:
	 * tombol lebih tinggi (2,15em, target sentuh + wajah terbaca di HP,
	 * bbox alpha memenuhi slot), daftar tetap scroll di child yang sama.
	 * Nama menyusut secukupnya (min 0,68em) supaya nama terpanjang
	 * (Katsuragi/Murakumo) tidak terpotong di kolom kontrol sempit. */
	fb_avatar_ensure();
	auto char_combo = [](const char *id, int *v) {
		bool changed = false;
		const float em = ImGui::GetFontSize();
		const float w = ImGui::GetContentRegionAvail().x;
		const float bw = (w - 4 * ImGui::GetStyle().ItemSpacing.x) / 5.0f;
		const float bh = em * 2.15f;
		const float avatar_w = em * 1.85f;
		int vis = 0;
		for (int i = 0; i < FB_CHAR_N; i++) {
			if (!fb_char_names[i]) continue;   /* pl25/26 ditahan v171 */
			if (vis++ % 5) ImGui::SameLine();
			char label[64]; snprintf(label, sizeof label, "##%s%d", id, i);
			/* v140: capture selection BEFORE the click mutates *v; re-testing
			 * *v == i after the click popped a colour never pushed when a
			 * new character was picked (ImGui assertion, force close on
			 * Nelliel's phone, log t820-v139-0128 session.prev). */
			const bool sel = *v == i;
			if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.62f, 0.10f, 1.0f));
			const bool clicked = ImGui::Button(label, ImVec2(bw, bh));
			if (sel) ImGui::PopStyleColor();
			const ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
			ImDrawList *dl = ImGui::GetWindowDrawList();
			const ImVec2 slot(p0.x + em * 0.16f, p0.y + em * 0.12f);
			if (!fb_avatar_draw(dl, i, slot, avatar_w, bh - em * 0.24f)) {
				/* fallback inisial: lingkaran + huruf pertama nama */
				const ImVec2 c(slot.x + avatar_w * 0.5f, p0.y + bh * 0.5f);
				dl->AddCircleFilled(c, em * 0.78f,
				                    ui::u32(sel ? ui::accent_ink : ui::card_hi, 0.9f), 24);
				char ini[2] = {fb_char_names[i][0], 0};
				const ImVec2 ts = ImGui::CalcTextSize(ini);
				dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f),
				            ui::u32(sel ? ui::accent : ui::text), ini);
			}
			const float name_x = slot.x + avatar_w + em * 0.20f;
			const float name_avail = p1.x - name_x - em * 0.12f;
			float fs = em;
			ImGui::PushFont(nullptr, fs);
			float tw = ImGui::CalcTextSize(fb_char_names[i]).x;
			ImGui::PopFont();
			if (tw > name_avail && tw > 0) {
				fs = em * name_avail / tw;
				if (fs < em * 0.68f) fs = em * 0.68f;
			}
			ImGui::PushFont(nullptr, fs);
			const ImVec2 ts = ImGui::CalcTextSize(fb_char_names[i]);
			dl->AddText(ImGui::GetFont(), fs,
			            ImVec2(name_x, p0.y + (bh - ts.y) * 0.5f),
			            ui::u32(sel ? ui::accent_ink : ui::text),
			            fb_char_names[i]);
			ImGui::PopFont();
			if (sel)
				dl->AddRect(p0, p1, ui::u32(ui::accent_hi),
				            ImGui::GetStyle().FrameRounding, 0, em * 0.09f);
			if (clicked) { *v = i; changed = true; }
		}
		return changed;
	};
	ui::row(ui_tr("game.freebattle_player"), nullptr);
	if (char_combo("freebattle_player", &player)) selector_changed();
	ui::row(ui_tr("game.freebattle_enemy"), nullptr);
	if (char_combo("freebattle_enemy", &enemy)) selector_changed();
	ui::row(ui_tr("game.freebattle_stage"), nullptr);
	{
		char cur_label[64]; snprintf(cur_label, sizeof cur_label, "%s", fb_stage_name(stage));
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::BeginCombo("##freebattle_stage", cur_label)) {
			/* v148 (video Nelliel): dropdown stage tidak bisa digeser
			 * sentuh -- popup combo bukan jendela halaman, menu_touch_scroll
			 * tidak pernah menyentuhnya. Drag vertikal di popup kini
			 * scroll daftar (momentum sama), tap tetap memilih. */
			{ ImGuiWindow *popup = ImGui::GetCurrentWindow();
			  menu_touch_scroll(&popup, &popup, 1); }
			for (int i = 0; i < FB_STAGE_N; i++) {
				char label[64]; snprintf(label, sizeof label, "%s", fb_stage_name(fb_stages[i]));
				if (ImGui::Selectable(label, stage == fb_stages[i])) {
					stage = fb_stages[i]; selector_changed();
				}
				if (stage == fb_stages[i]) ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
	}
	ui::row(ui_tr("game.freebattle_isolate"), ui_tr("game.freebattle_isolate_help"));
	if (ui::toggle("freebattle_isolate", &isolate)) {
		settings_set_own("freebattle_isolate_ingame", isolate ? "1" : "0");
		save_settings();
		fprintf(stderr, "freebattle ui: save isolation %s (in-game panel)\n", isolate ? "ON" : "OFF");
	}
	/* v131: HP/SP penuh pemain bisa dimatikan (normal seperti misi biasa).
	 * Berlaku langsung frame berikutnya (cheats.c membaca setting per frame),
	 * tersimpan; saat Free Battle mati toggle hanya menyimpan pilihan. */
	ui::row(ui_tr("game.freebattle_hpsp_full"), ui_tr("game.freebattle_hpsp_full_help"));
	if (ui::toggle("freebattle_hpsp_full", &hpsp_full)) {
		settings_set_own("freebattle_hpsp_full", hpsp_full ? "1" : "0");
		settings_set_own("freebattle_fullmax",
		                 (settings_int("freebattle_active", 1) && hpsp_full) ? "1" : "0");
		save_settings();
		fprintf(stderr, "freebattle ui: hp/sp full %s (in-game panel, freebattle %s; %s)\n",
		        hpsp_full ? "ON" : "OFF",
		        settings_int("freebattle_active", 1) ? "ON" : "OFF",
		        settings_int("freebattle_active", 1) ? "applies next frame" : "saved for next Mulai");
	}
	/* v132 level/stat maks: hook init cast memaksa level indeks 49
	 * (level 50) supaya stat diambil dari tabel parameter game sendiri.
	 * Berlaku load misi berikutnya, tersimpan, hanya selama Free Battle
	 * nyala. Default Pemain maks; Keduanya ikut memaksimalkan musuh. */
	ui::row(ui_tr("game.freebattle_level_max"), ui_tr("game.freebattle_level_max_help"));
	{
		const char *names[3] = {ui_tr("game.freebattle_level_normal"),
		                        ui_tr("game.freebattle_level_player"),
		                        ui_tr("game.freebattle_level_both")};
		int v = level_max;
		if (ui::segmented(names, 3, &v, false, "freebattle_level_max") && v != level_max) {
			level_max = v;
			char b[16]; snprintf(b, sizeof b, "%d", level_max);
			settings_set_own("freebattle_level_max", b);
			save_settings();
			fprintf(stderr, "freebattle ui: level/stat max %s (in-game panel, freebattle %s; "
			        "applies at next mission load)\n",
			        level_max == 2 ? "player+enemy" : level_max == 1 ? "player" : "off (normal)",
			        cur.enabled ? "ON" : "OFF");
		}
	}
	/* v173 Practice: AI hanya perilaku brain (Diam diam, Pasif
	 * lambat, Normal asli, Agresif cepat, Maks tercepat); level
	 * pemain+musuh tidak diubah Practice. Berlaku load berikutnya. */
	ui::row(ui_tr("game.freebattle_practice"), ui_tr("game.freebattle_practice_help"));
	if (ui::toggle("freebattle_practice", &practice)) {
		settings_set_own("freebattle_practice", practice ? "1" : "0");
		save_settings();
		fprintf(stderr, "freebattle ui: practice %s (in-game panel, freebattle %s; "
		        "applies at next mission load)\n",
		        practice ? "ON" : "OFF", cur.enabled ? "ON" : "OFF");
	}
	ui::row(ui_tr("game.freebattle_ai"), ui_tr("game.freebattle_ai_help"));
	{
		const char *names[5] = {ui_tr("game.freebattle_ai_diam"),
		                        ui_tr("game.freebattle_ai_pasif"),
		                        ui_tr("game.freebattle_ai_normal"),
		                        ui_tr("game.freebattle_ai_agresif"),
		                        ui_tr("game.freebattle_ai_maks")};
		int v = practice_ai;
		if (ui::segmented(names, 5, &v, false, "freebattle_ai") && v != practice_ai) {
			practice_ai = v;
			char b[16]; snprintf(b, sizeof b, "%d", practice_ai);
			settings_set_own("freebattle_ai", b);
			save_settings();
			static const char *const ai_names[] = {"Diam", "Pasif", "Normal", "Agresif", "Maks"};
			fprintf(stderr, "freebattle ui: practice ai=%s(%d) (in-game panel, practice %s; "
			        "applies at next mission load)\n",
			        ai_names[practice_ai], practice_ai, practice ? "ON" : "OFF");
		}
	}
	ui::row(ui_tr("game.freebattle_apply"), nullptr);
	{ char apply_id[160]; snprintf(apply_id, sizeof apply_id, "%s##freebattle_start", ui_tr("game.freebattle_apply"));
	if (ImGui::Button(apply_id, ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
		if (g_fb_preload) {
			/* Mulai preload: snapshot pilihan panel, lepas tahan
			 * Continue, panel -> cover singkat. Apply overlay +
			 * counter TIDAK sekarang: tick scene12 saat Dojo siap
			 * (fb_launcher_start_tick), lalu Homura misi1. */
			if (!settings_int("freebattle_active", 1) || fb_session_pending_off()) {
				snprintf(status, sizeof status, "%s",
				         "Free Battle MATI: nyalakan dulu, atau Kembali ke launcher.");
				fprintf(stderr, "freebattle preload: Mulai ditolak intent OFF/pending (Continue tetap ditahan)\n");
			} else {
				save_pending();
				char v[16];
				snprintf(v, sizeof v, "%d", hpsp_full ? 1 : 0);
				settings_set_own("freebattle_hpsp_full", v);
				settings_set_own("freebattle_fullmax", v);
				snprintf(v, sizeof v, "%d", level_max);
				settings_set_own("freebattle_level_max", v);
				snprintf(v, sizeof v, "%d", practice ? 1 : 0);
				settings_set_own("freebattle_practice", v);
				snprintf(v, sizeof v, "%d", practice_ai);
				settings_set_own("freebattle_ai", v);
				settings_set_own("freebattle_isolate_ingame",
				                 isolate ? "1" : "0");
				snprintf(v, sizeof v, "%d", fb_selected_save_slot());
				settings_set_own("freebattle_save_slot", v);
				settings_set_own("freebattle_active", "1");
				settings_set_own("freebattle_cpu_start", "0");
				save_settings();
				if (fb_preload_mulai()) {
					fprintf(stderr, "freebattle preload: Mulai player=%s enemy=%s stage=bg%d hpsp-full=%d level-max=%d practice=%d ai=%d isolate=%d save-slot=%d title-ready=%d, Continue dilepas, cover singkat sampai Dojo apply+counter\n",
					        fb_char_names[player], fb_char_names[enemy],
					        stage, hpsp_full ? 1 : 0, level_max,
					        practice ? 1 : 0, practice_ai,
					        isolate ? 1 : 0, fb_selected_save_slot(),
					        fb_preload_title_ready());
					fb_log_save_source("preload-mulai");
					g_fb_preload = false; g_fb_from_shortcut = false;
					g_fb_mode_ui = false;
					g_open = false; apply_pause();
				}
			}
		} else if (!g_fb_from_wireless && !g_fb_from_shortcut) {
			save_pending();
			settings_set_own("freebattle_active", "1"); save_settings();
			snprintf(status, sizeof status, "%s",
			         "Pilihan disimpan. Buka menu Nirkabel lalu Mulai Free Battle.");
			fprintf(stderr, "freebattle ui: Mulai dari setting hanya snapshot (v175; overlay ditulis sekali saat Mulai dari Nirkabel)\n");
		} else {
		/* v175 satu-satunya tulis overlay: atomik saat Mulai,
		 * sebelum counter/scene11; fingerprint 005 dikecualikan
		 * dari rescan, jadi tidak rebuild entry map tengah load. */
		if (!settings_int("freebattle_active", 1) || fb_session_pending_off()) {
			snprintf(status, sizeof status, "%s",
			         "Free Battle MATI: nyalakan dulu, atau tunggu OFF pending selesai.");
			fprintf(stderr, "freebattle ui: Mulai ditolak intent OFF/pending (v175 counter tidak naik)\n");
		} else if (freebattle_apply_ui(player, enemy, stage, isolate, status, sizeof status)) {
		fb_current(fb_fs_root(), &cur);
		if (cur.enabled && cur.player == player && cur.enemy == enemy && cur.stage == stage) {
			/* v147 mode Nirkabel CPU sendiri: skip pemeriksaan
			 * jaringan/lobby, langsung battle 1vs1 arena pilihan
			 * tanpa trigger misi/Girl's Heart. Hook begin-frame
			 * menjalankan SetData+scene battle (log wireless cpu). */
			{ char cv[16]; snprintf(cv, sizeof cv, "%d", settings_int("freebattle_cpu_counter", 0) + 1);
			  settings_set_own("freebattle_cpu_counter", cv); }
			settings_set_own("freebattle_cpu_start", "1"); save_settings();
			fprintf(stderr, "freebattle mode: start requested player=%s enemy=%s stage=bg%d entry=%s (v149 direct battle, no mission trigger)\n",
			        fb_char_names[player], fb_char_names[enemy], stage,
			        g_fb_from_shortcut ? "launcher-shortcut" : "wireless");
			g_fb_from_wireless = false; g_fb_from_shortcut = false; g_fb_mode_ui = false;
			g_open = false; apply_pause();
		}
		}
		}
	} }
	{
		char line[640];
		if (status[0]) snprintf(line, sizeof line, "%s", status);
		else if (settings_int("freebattle_active", 1) && !fb_session_pending_off())
			snprintf(line, sizeof line, ui_tr("game.freebattle_on"),
			         fb_char_names[player], fb_char_names[enemy], stage,
			         fb_char_names[player]);
		else snprintf(line, sizeof line, "%s", ui_tr("game.freebattle_off"));
		ImGui::PushTextWrapPos(0.0f); ImGui::TextWrapped("%s", line); ImGui::PopTextWrapPos();
	}
}
/* v150 UI mode Free Battle sendiri (Nelliel: jangan pake setting):
 * menu Nirkabel membuka jendela ini saja -- judul FREE BATTLE, pilihan
 * pemain/musuh/tempat/full max, Mulai/Kembali -- tanpa tab/halaman
 * setting. Battle/spawn memakai jalur Girl's Heart (placement arena
 * pemain pilihan). */
static void build_freebattle_mode(void) {
	ImGuiIO &io = ImGui::GetIO(); const float em = ImGui::GetFontSize();
	if (g_fb_preload) {
		/* Backdrop opak preload: boot (logo/movie/title) jalan
		 * di belakang panel tapi tidak terlihat bocor di tepi
		 * jendela; guest tidak dipause. */
		ImGui::GetBackgroundDrawList()->AddRectFilled(
			ImVec2(0, 0), io.DisplaySize, IM_COL32(24, 20, 19, 255));
	}
	const float W = io.DisplaySize.x - 1.2f * em < 64 * em ? io.DisplaySize.x - 1.2f * em : 64 * em;
	const float H = io.DisplaySize.y - 0.8f * em;
	ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(W, H), ImGuiCond_Always);
	ImGui::Begin("##freebattle-mode", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
	ui::heading("FREE BATTLE", em * 1.35f);
	if (g_fb_preload)
		ImGui::TextWrapped("%s", fb_preload_title_ready()
			? "Game siap di belakang panel. Pilih lalu Mulai — save dimuat sesudah Mulai."
			: "Game memuat di belakang panel. Pilih lalu Mulai — save dimuat sesudah Mulai.");
	g_fb_panel_open = true;
	/* v152 (video Nelliel v151): panel mode sendiri tidak bisa
	 * digeser sentuh -- jendela ini tidak pernah memakai
	 * menu_touch_scroll halaman setting. Baris kini di child
	 * scroll sendiri (Kembali tetap di kaki, selalu terjangkau)
	 * + drag vertikal scroll dengan momentum sama. */
	ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, em * 0.72f);
	ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, em * 2.2f);
	ImGui::BeginChild("freebattle-mode-rows", ImVec2(0, -(ImGui::GetFrameHeightWithSpacing() + em * 0.4f)),
	                  ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
	if (ui::rows_begin("freebattle-mode")) { freebattle_rows(); ui::rows_end(); }
	ImGuiWindow *fb_rows_win = ImGui::GetCurrentWindow();
	ImGui::EndChild();
	ImGui::PopStyleVar(2);
	menu_touch_scroll(&fb_rows_win, &fb_rows_win, 1);
	if (ImGui::Button(g_fb_preload ? "Kembali ke launcher##freebattle_mode_back"
	                               : "Kembali##freebattle_mode_back",
	                  ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
		if (g_fb_preload) {
			/* Kembali preload = tutup game ke launcher: battle
			 * tidak start, tidak bocor ke title/Dojo manual,
			 * save tidak disentuh. Proses :game keluar lewat
			 * overlay_wants_quit (window.c), launcher tampil lagi. */
			fprintf(stderr, "freebattle preload: Kembali ke launcher, tutup game tanpa start battle generation=%d title-ready=%d\n",
			        fb_shortcut_generation(), fb_preload_title_ready());
			fb_shortcut_cancel_all();
			g_want_quit = true;
		} else {
			fprintf(stderr, "freebattle mode: UI mode sendiri ditutup entry=%s, kembali ke menu game (v150; Nirkabel tetap pintu manual)\n",
			        g_fb_from_wireless ? "wireless" : "setting");
			g_fb_mode_ui = false; g_fb_from_wireless = false; g_fb_from_shortcut = false;
			fb_shortcut_cancel();
			g_open = false; apply_pause();
		}
	}
	ImGui::End();
}
/* v129 SAVE STATE: 3 slot snapshot savedata0 (bukan RAM/thread emulator;
 * load berlaku Main/restart berikutnya supaya game membaca save dari awal). */
static void savestate_rows(void) {
	static char status[256] = "";
	ui::row("SAVE STATE", "Slot snapshot save game. Simpan menyalin savedata0 ke slot; Muat mengembalikan slot ke savedata0 dan berlaku saat Main berikutnya (restart game). Bukan save state RAM di tengah battle.");
	for (int slot = 1; slot <= 3; slot++) {
		char label[64]; snprintf(label, sizeof label, "Slot %d", slot);
		ui::row(label, nullptr);
		char bl[64]; snprintf(bl, sizeof bl, "Simpan##ss%d", slot);
		if (ImGui::Button(bl)) {
			char src[1200], dst[1200], err[256] = "";
			snprintf(src, sizeof src, "%s/savedata0", fb_fs_root());
			snprintf(dst, sizeof dst, "%s/savestate/slot%d", fb_fs_root(), slot);
			fb_delete_tree(dst);
			if (fb_copy_tree(src, dst, err, sizeof err)) snprintf(status, sizeof status, "Save state gagal: %s", err);
			else { snprintf(status, sizeof status, "Save state slot %d tersimpan.", slot); fprintf(stderr, "savestate: saved slot %d\n", slot); }
		}
		ImGui::SameLine();
		snprintf(bl, sizeof bl, "Muat##ss%d", slot);
		if (ImGui::Button(bl)) {
			char src[1200], dst[1200], err[256] = "";
			snprintf(src, sizeof src, "%s/savestate/slot%d", fb_fs_root(), slot);
			snprintf(dst, sizeof dst, "%s/savedata0", fb_fs_root());
			struct stat st;
			if (stat(src, &st) || !S_ISDIR(st.st_mode)) snprintf(status, sizeof status, "Slot %d kosong.", slot);
			else if (fb_copy_tree(src, dst, err, sizeof err)) snprintf(status, sizeof status, "Muat save state gagal: %s", err);
			else { snprintf(status, sizeof status, "Slot %d dimuat. Keluar lalu Main lagi supaya terbaca.", slot); fprintf(stderr, "savestate: loaded slot %d (applies next Play)\n", slot); }
		}
	}
	if (status[0]) { ImGui::PushTextWrapPos(0.0f); ImGui::TextWrapped("%s", status); ImGui::PopTextWrapPos(); }
}
extern "C" int cheats_count(void); extern "C" void cheats_get(int i, char *name, int nn, char *note, int nnote, int *is_on); extern "C" void cheats_set(int i, int is_on);   /* (CHEAT-01: cheats.c) */
static void page_game(void) {
	prefs_load();
	section_label(ui_tr("sec.game_play"));
	if (!ui::rows_begin("game")) return;
	freebattle_rows();   /* Free Battle in-game (v146: hanya dari setting Game, bukan Nirkabel Lokal) */
	savestate_rows();   /* v129 save state slot */
	ui::row(ui_tr("game.fps"), ui_tr("game.fps_help"), note_flt("frame_rate", P.fr));
	{	/* only the rates this game's pack allows (RECOMP_FRAME_RATES; frame_rates.h), the one it runs at selected */
		static const char *const all[4] = {"30##fr", "Native 45##fr", "Native 60##fr", "120##fr"};
		int l[4], n = fr_list(display_frame_rates_allowed(), l), cur = fr_effective(P.fr, display_frame_rates_allowed()), v = 0;
		const char *names[4]; for (int i = 0; i < n; i++) { names[i] = all[l[i] >= 120 ? 3 : l[i] >= 60 ? 2 : l[i] >= 45 ? 1 : 0]; if (l[i] == cur) v = i; }
		if (ui::segmented(names, n, &v)) set_frame_rate(l[v]);
		{   /* Senran v82: requested vs effective, so movie fallback is never mistaken for native 60 */
			DisplayNativeStats ns{}; display_native_stats(&ns);
			char b[192];
			if (ns.requested >= 45)
				std::snprintf(b, sizeof b, ui_tr(ns.fallback == 1 ? "game.native60_movie" : "game.native60_status"),
				              ns.effective, (double)ns.guest_fps, (double)ns.dt_ms, (double)ns.edges);
			else std::snprintf(b, sizeof b, "%s", ui_tr("game.native60_off"));
			ImGui::PushTextWrapPos(0.0f); ImGui::TextDisabled("%s", b); ImGui::PopTextWrapPos();
		}
		/* a pack's RECOMP_FRAME_RATES_FAST: the rates still offered, with a hint that the game runs faster at them (owner 2026-11-18) */
		char w[32]; if (fr_fast_words(display_frame_rates_fast(), ui_tr("common.and"), w, sizeof w)) {
			char h[160]; std::snprintf(h, sizeof h, ui_tr("game.fps_fast"), w);
			ImGui::PushTextWrapPos(0.0f); ImGui::TextColored(ui::warn, "%s", h); ImGui::PopTextWrapPos();
		} }
	{	/* (GAME-LANG) the Vita system language games see (game_lang.h; apputil.c reads it once, at the game's start) */
		char cur[16]; settings_str("game_lang", "auto", cur, sizeof cur);
		ui::row(ui_tr("game.lang"), ui_tr("game.lang_help"), note_s("game_lang", ui_tr("mark.after_restart")));
		static char labels[GAME_LANG_N + 1][48]; const char *names[GAME_LANG_N + 1];
		tr_suf(ui_tr("set.lang_auto"), "##gl", labels[0], sizeof labels[0]); names[0] = labels[0];
		int v = 0;
		for (int i = 0; i < GAME_LANG_N; i++) {
			snprintf(labels[i + 1], sizeof labels[i + 1], "%s##gl", game_langs[i].name); names[i + 1] = labels[i + 1];
			if (!strcmp(cur, game_langs[i].key)) v = i + 1;
		}
		if (ui::segmented(names, GAME_LANG_N + 1, &v)) { settings_set_str("game_lang", v ? game_langs[v - 1].key : "auto"); save_settings(); }
	}
	if (game_option("fov")) {
		ui::row(ui_tr("game.fov"), ui_tr("game.fov_help"));
		ImGui::SetNextItemWidth(-FLT_MIN); if (ui::slider_float("##fov", &P.fov, 0.75f, 1.5f, "%.2f×")) set_fov(P.fov);
	}
	if (game_option("view_distance")) {
		ui::row(ui_tr("game.view"), ui_tr("game.view_help"));
		ImGui::SetNextItemWidth(-FLT_MIN); if (ui::slider_float("##view", &P.view, 1.0f, 3.0f, "%.2f×")) set_view(P.view);
	}
	if (game_option("scenery_detail")) {
		ui::row(ui_tr("game.scen"), ui_tr("game.scen_help"));
		ImGui::SetNextItemWidth(-FLT_MIN); if (ui::slider_float("##scen", &P.scen, 1.0f, 8.0f, "%.1f×")) set_scen(P.scen);
	}
	if (game_option("character_detail")) {
		ui::row(ui_tr("game.chr"), ui_tr("game.chr_help"));
		ImGui::SetNextItemWidth(-FLT_MIN); if (ui::slider_float("##chr", &P.chr, 1.0f, 8.0f, "%.1f×")) set_chr(P.chr);
	}
	if (game_option("skip_mission_intros")) {
		ui::row(ui_tr("game.skip_intro"), ui_tr("game.skip_intro_help"));
		bool on = settings_int("skip_mission_intros", 0) != 0;
		if (ui::toggle("skip_mission_intros", &on)) { settings_set_int("skip_mission_intros", on ? 1 : 0); settings_save(); }
	}
	if (display_pstv_looked()) {   /* (display.c's PS TV mode: a game with a PS TV layout of its own) */
		ui::row(ui_tr("game.layout"), ui_tr("game.layout_help"), note_int("controller_layout", settings_int("controller_layout", 0), ui_tr("mark.after_restart")));
		{	char t0[48], t1[48], t2[48];
			const char *names[3] = {tr_suf(ui_tr("game.layout_ask"), "##cl", t0, sizeof t0), tr_suf(ui_tr("common.std"), "##cl", t1, sizeof t1),
			                        tr_suf("PS TV", "##cl", t2, sizeof t2)};
			int v = settings_int("controller_layout", 0); if (v < 0 || v > 2) v = 0;   /* (the setting's values: 0 ask, 1 standard (touch), 2 PS TV) */
			if (ui::segmented(names, 3, &v)) { settings_set_int("controller_layout", v); save_settings(); } }
	}
	if (game_option("online")) {
		ui::row(ui_tr("game.online"), ui_tr("game.online_help"), note_int("online", settings_int("online", 1), ui_tr("mark.after_restart")));
		if (net_online_needs()) { char t[160]; snprintf(t, sizeof t, ui_tr("game.needs_update"), net_online_needs()); ImGui::TextWrapped("%s", t); }
		else { bool on = settings_int("online", 1) != 0; if (ui::toggle("online", &on)) { settings_set_int("online", on ? 1 : 0); save_settings(); } }
		if (net_online()) {   /* how it stands (status.c), every half second */
			static OnlineStatus st; static double at = -1; const double now = ImGui::GetTime();
			if (at < 0 || now - at > 0.5) { online_status(&st); at = now; }
			char a[160], b[160], c2[160];
			if (!st.started) { snprintf(a, sizeof a, "%s", ui_tr("game.status_starting")); b[0] = c2[0] = 0; }
			else {
				if (st.linked) snprintf(a, sizeof a, ui_tr(st.linked == 1 ? "game.status_linked_1" : "game.status_linked_n"), st.linked);
				else snprintf(a, sizeof a, "%s", ui_tr("game.status_looking"));
				{	const int n = st.rooms_heard + st.rooms_mine;
					snprintf(b, sizeof b, ui_tr(n == 1 ? "game.rooms_1" : "game.rooms_n"), n, st.rooms_mine ? ui_tr("game.rooms_yours") : ""); }
				if (!st.port) snprintf(c2, sizeof c2, "%s", ui_tr("game.status_port_none"));
				else if (st.pub[0]) snprintf(c2, sizeof c2, ui_tr("game.status_internet"), st.pub, st.dht_nodes);
				else snprintf(c2, sizeof c2, st.dht_nodes ? ui_tr("game.status_reaching") : ui_tr("game.status_reaching0"), st.dht_nodes);
			}
			ui::row(ui_tr("game.online_now"), st.clash ? ui_tr("game.clash") : nullptr);
			ImGui::TextWrapped("%s", a); if (b[0]) { ImGui::PushStyleColor(ImGuiCol_Text, ui::muted); ImGui::TextWrapped("%s", b); ImGui::TextWrapped("%s", c2); ImGui::PopStyleColor(); }
		}
		static char oid[32], srv[128]; static int loaded, epoch;
		if (!loaded || epoch != g_prefs_epoch) { loaded = 1; epoch = g_prefs_epoch; settings_str("online_id", "", oid, sizeof oid); for (const char *tag : {"ntv_", "nativ_", "ativ_"}) if (!strncasecmp(oid, tag, strlen(tag))) { memmove(oid, oid + strlen(tag), strlen(oid) - strlen(tag) + 1); break; } oid[10] = 0; settings_str("private_server", "", srv, sizeof srv); }
		ui::row(ui_tr("game.online_name"), ui_tr("game.online_name_help"), note_s("online_id", ui_tr("mark.after_restart")));
		{	ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("ntv_"); ImGui::SameLine(0, 0);
			ImGui::SetNextItemWidth(-FLT_MIN); ImGui::InputText("##oid", oid, 11);
			int ok = 1, n = (int)strlen(oid);
			for (int i = 0; i < n; i++) if (!isalnum((unsigned char)oid[i]) && oid[i] != '-' && oid[i] != '_') ok = 0;
			if (ImGui::IsItemDeactivatedAfterEdit() && ok) { settings_set_str("online_id", oid); save_settings(); }
			if (!ok) { ImGui::PushStyleColor(ImGuiCol_Text, ui::muted); ImGui::TextUnformatted(ui_tr("game.name_invalid")); ImGui::PopStyleColor(); }
		}
		if (game_option("private_server")) {   /* (a game whose online needs its makers' servers) */
			ui::row(ui_tr("game.private_server"), ui_tr("game.private_server_help"));
			ImGui::SetNextItemWidth(-FLT_MIN); ImGui::InputText("##srv", srv, sizeof srv); if (ImGui::IsItemDeactivatedAfterEdit()) { settings_set_str("private_server", srv); save_settings(); }
		}
	}
	{   /* v113: built-in PCSE00787 1.00 cheats (senran_cheats.h), default off, own-file keys */
		ui::row(ui_tr("game.cheats"), ui_tr("game.cheats_builtin_help"));
		struct { const char *key, *label, *help, *id; } bi[] = {
			{"cheat_hp", "game.cheat_hp", "game.cheat_hp_help", "cheat_hp"},
			{"cheat_sp", "game.cheat_sp", "game.cheat_sp_help", "cheat_sp"},
			{"cheat_zeni", "game.cheat_zeni", "game.cheat_zeni_help", "cheat_zeni"},
		};
		for (auto &c : bi) {
			ui::row(ui_tr(c.label), ui_tr(c.help));
			bool b = settings_int(c.key, 0) != 0;
			if (ui::toggle(c.id, &b)) { settings_set_own(c.key, b ? "1" : "0"); save_settings(); }
		}
	}
	if (cheats_count() == 0) {
		ui::row(ui_tr("game.cheats_file"), ui_tr("game.cheats_none"));
	}
	if (cheats_count() > 0 && group_open("cheat", "Cheat")) {   /* (CHEAT-01) the player's cheats file (cheats.c): each switched here, from the next frame */
		ui::row(ui_tr("game.cheats_file"), ui_tr("game.cheats_help"));
		for (int i = 0, n = cheats_count(); i < n; i++) {
			char name[80], note[160], id[24]; int is_on = 0; cheats_get(i, name, sizeof name, note, sizeof note, &is_on);
			char help[220]; if (note[0]) snprintf(help, sizeof help, "%s: %s", ui_tr("game.cheat_unsupported"), note);
			char label[120]; if (note[0]) snprintf(label, sizeof label, "%s (%s)", name, ui_tr("game.cheat_unsupported")); else snprintf(label, sizeof label, "%s", name);
			ui::row(label, note[0] ? help : nullptr);
			snprintf(id, sizeof id, "cheat%d", i);
			bool b = is_on != 0; if (ui::toggle(id, &b)) { cheats_set(i, b ? 1 : 0); save_settings(); }
		}
	}
	{   /* v185 MODS hierarki Nelliel: MODS Buka/Tutup default
	     * tertutup -> Umum/Karakter/Kostum/Lainnya Buka/Tutup
	     * -> Karakter per karakter Buka/Tutup -> daftar mod.
	     * Satu mod satu grup (mods_classify.h), nomor baris =
	     * peringkat prioritas global, toggle .off sama persis.
	     * Badan Miyabi di Karakter > Ikaruga. */
		const std::vector<ModRow> &mods = mods_list_cached();
		static bool mods_root_open = false;
		static bool mods_top_open[4] = {};
		static bool mods_char_open[25] = {};
		int total_all = (int)mods.size(), on_all = 0;
		for (const ModRow &m : mods) if (m.on) on_all++;
		char root_label[128];
		snprintf(root_label, sizeof root_label, "%s (%d/%d %s)",
		         ui_tr("game.mods"), on_all, total_all,
		         ui_tr("game.mods_on"));
		ui::row(root_label, ui_tr("game.mods_help"));
		{ char btn[96];
		  snprintf(btn, sizeof btn, "%s##mods_root",
		           ui_tr(mods_root_open ? "game.mods_close" : "game.mods_open"));
		  if (ImGui::Button(btn)) {
			mods_root_open = !mods_root_open;
			fprintf(stderr, "mods ui: root %s (%d mods, %d on; hierarki v185 Umum/Karakter/Kostum/Lainnya)\n",
			        mods_root_open ? "expanded" : "collapsed",
			        total_all, on_all);
		  } }
		if (mods_root_open) {
			static const char *const group_keys[4] = {
				"game.mods_general", "game.mods_character",
				"game.mods_costume", "game.mods_other"};
			static const char *const group_names[4] = {
				"Umum", "Karakter", "Kostum", "Lainnya"};
			auto mod_rows = [&](int group, int primary) {
				int shown = 0;
				for (size_t i = 0; i < mods.size(); i++) {
					if (mods[i].group != group) continue;
					if (group == MODS_GROUP_KARAKTER
					    && mods[i].primary != primary) continue;
					shown++;
					char label[224], id[96];
					const char *suffix = "";
					char suffix_buf[96] = "";
					if (group == MODS_GROUP_KOSTUM
					    && mods[i].primary >= 0) {
						snprintf(suffix_buf, sizeof suffix_buf,
						         " (%s)", MOD_CHAR_NAMES[mods[i].primary]);
						suffix = suffix_buf;
					} else if (mods[i].chars.size() > 1) {
						snprintf(suffix_buf, sizeof suffix_buf,
						         " (%zu %s)", mods[i].chars.size(),
						         ui_tr("game.mods_character"));
						suffix = suffix_buf;
					}
					snprintf(label, sizeof label, "  %zu. %s%s",
					         i + 1, mods[i].label.c_str(), suffix);
					ui::row(label, nullptr);
					snprintf(id, sizeof id, "mod_on_%zu", i);
					bool on = mods[i].on;
					if (ui::toggle(id, &on)) mods_set_on(mods[i], on);
				}
				if (!shown) {
					ui::row(ui_tr("game.mods_none"), nullptr);
					ImGui::TextUnformatted("-");
				}
			};
			for (int g = 0; g < 4; g++) {
				int total = 0, on_n = 0;
				for (const ModRow &m : mods)
					if (m.group == g) { total++; if (m.on) on_n++; }
				char glabel[128], gbtn[96];
				if (total) snprintf(glabel, sizeof glabel,
					"  %s (%d/%d %s)", ui_tr(group_keys[g]),
					on_n, total, ui_tr("game.mods_on"));
				else snprintf(glabel, sizeof glabel, "  %s (%s)",
					ui_tr(group_keys[g]),
					ui_tr("game.mods_none_short"));
				ui::row(glabel, nullptr);
				snprintf(gbtn, sizeof gbtn, "%s##mods_top_%d",
					ui_tr(mods_top_open[g] ? "game.mods_close"
					                       : "game.mods_open"), g);
				if (ImGui::Button(gbtn)) {
					mods_top_open[g] = !mods_top_open[g];
					if (mods_top_open[g])
						fprintf(stderr, "mods ui: group %s expanded (%d mods, %d on; hierarki v185)\n",
						        group_names[g], total, on_n);
				}
				if (!mods_top_open[g]) continue;
				if (g != MODS_GROUP_KARAKTER) {
					mod_rows(g, -1);
					continue;
				}
				for (int cid = 0; cid < 25; cid++) {
					int ctotal = 0, con = 0;
					for (const ModRow &m : mods)
						if (m.group == MODS_GROUP_KARAKTER
						    && m.primary == cid) {
							ctotal++; if (m.on) con++;
						}
					if (!ctotal && cid != 1) continue;
					char clabel[128], cbtn[96];
					if (ctotal) snprintf(clabel, sizeof clabel,
						"    %s (%d/%d %s)", MOD_CHAR_NAMES[cid],
						con, ctotal, ui_tr("game.mods_on"));
					else snprintf(clabel, sizeof clabel,
						"    %s (%s)", MOD_CHAR_NAMES[cid],
						ui_tr("game.mods_none_short"));
					ui::row(clabel, nullptr);
					snprintf(cbtn, sizeof cbtn,
						"%s##mods_char_%d",
						ui_tr(mods_char_open[cid]
						      ? "game.mods_close" : "game.mods_open"),
						cid);
					if (ImGui::Button(cbtn)) {
						mods_char_open[cid] = !mods_char_open[cid];
						if (mods_char_open[cid])
							fprintf(stderr, "mods ui: character %s expanded (%d mods, %d on; hierarki v185)\n",
							        MOD_CHAR_NAMES[cid], ctotal, con);
					}
					if (!mods_char_open[cid]) continue;
					mod_rows(MODS_GROUP_KARAKTER, cid);
					if (cid == 1) {
						struct { const char *key, *label, *id; int def; } body[2] = {
							{"miyabi_body_normal", "game.mods_body_normal", "##body_normal", 0},
							{"miyabi_body_transform", "game.mods_body_transform", "##body_transform", 1}};
						for (auto &b : body) {
							ui::row(ui_tr(b.label), ui_tr("game.mods_body_help"));
							char t0[48], t1[48];
							const char *names[2] = {
								tr_suf("Ikaruga", b.id, t0, sizeof t0),
								tr_suf("Miyabi", b.id, t1, sizeof t1)};
							int v = settings_int(b.key, b.def) ? 1 : 0;
							if (ui::segmented(names, 2, &v)) {
								settings_set_own(b.key, v ? "1" : "0");
								save_settings();
								fprintf(stderr, "mods ui: body normal=%s transform=%s (saved; applies at next mission load)\n",
								        settings_int("miyabi_body_normal", 0) ? "Miyabi" : "Ikaruga",
								        settings_int("miyabi_body_transform", 1) ? "Miyabi" : "Ikaruga");
							}
						}
					}
				}
			}
			if (mods_update_present()) {
				ui::row(ui_tr("game.mods_update"), nullptr);
				ImGui::TextUnformatted(ui_tr(mods_update_on()
					? "game.mods_on" : "game.mods_off"));
			}
		}
	}
	ui::rows_end();
	section_label(ui_tr("sec.game_lang"));
	if (!ui::rows_begin("game-sound")) return;
	ui::row(ui_tr("game.volume"), ui_tr("game.volume_help"), note_flt("volume", P.vol));
	{ float pct = P.vol * 100.0f; ImGui::SetNextItemWidth(-FLT_MIN); if (ui::slider_float("##vol", &pct, 0.0f, 100.0f, "%.0f%%")) set_volume(pct / 100.0f); }
	ui::row(ui_tr("game.audio_backend"), ui_tr("game.audio_backend_help"),
		note_int("audio_backend", settings_int("audio_backend", 1), ui_tr("mark.after_restart")));
	{ char t0[32], t1[32];
		const char *names[2] = {tr_suf("SDL", "##ab", t0, sizeof t0), tr_suf("Cubeb", "##ab", t1, sizeof t1)};
		int v = settings_int("audio_backend", 1) ? 1 : 0;
		if (ui::segmented(names, 2, &v)) { settings_set_int("audio_backend", v); save_settings(); } }
	ui::row(ui_tr("game.audio_latency"), ui_tr("game.audio_latency_help"),
		note_int("audio_latency", settings_int("audio_latency", 1), ui_tr("mark.after_restart")));
	{ char t0[48], t1[48], t2[48];
		const char *names[3] = {tr_suf(ui_tr("game.audio_latency_low"), "##al", t0, sizeof t0),
		                        tr_suf(ui_tr("game.audio_latency_balanced"), "##al", t1, sizeof t1),
		                        tr_suf(ui_tr("game.audio_latency_stable"), "##al", t2, sizeof t2)};
		int v = settings_int("audio_latency", 1); if (v < 0) v = 0; if (v > 2) v = 2;
		if (ui::segmented(names, 3, &v)) { settings_set_int("audio_latency", v); save_settings(); } }
	ui::rows_end();
}
extern "C" int camera_light(void); extern "C" void camera_light_set(int on);
static void section_label(const char *s) {   /* v109: red banner plate like the mockup's section ribbon */
	ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.55f));
	const float em = ImGui::GetFontSize();
	const ImVec2 p = ImGui::GetCursorScreenPos(), ts = ImGui::CalcTextSize(s);
	ImDrawList *dl = ImGui::GetWindowDrawList();
	/* v111: text inset clear of the banner's baked border/ribbon tip */
	const ImVec2 b0(p.x, p.y), b1(p.x + ts.x + em * 1.9f, p.y + ts.y + em * 0.62f);
	if (!ui::plate_draw(dl, ui::PLATE_BANNER, b0, b1)) {
		dl->AddRectFilled(b0, ImVec2(b1.x - em * 0.45f, b1.y), ui::u32(ui::plate_red), em * 0.18f);
		dl->AddRect(b0, ImVec2(b1.x - em * 0.45f, b1.y), ui::u32(ui::accent, 0.8f), em * 0.18f, 0, 1.5f);
		dl->AddTriangleFilled(ImVec2(b1.x - em * 0.45f, b0.y), ImVec2(b1.x, (b0.y + b1.y) * 0.5f), ImVec2(b1.x - em * 0.45f, b1.y), ui::u32(ui::plate_red));
	}
	dl->AddText(ImVec2(b0.x + em * 0.75f, (b0.y + b1.y - ts.y) * 0.5f), IM_COL32(255, 237, 194, 255), s);
	ImGui::Dummy(ImVec2(b1.x - b0.x, b1.y - b0.y));
}
#ifndef __ANDROID__
static void reference_table(const char *id, int (*count)(void), void (*row)(int, const char **, const char **, const char **)) {
	if (!ImGui::BeginTable(id, 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) return;
	ImGui::TableSetupColumn(ui_tr("ctrl.action")); ImGui::TableSetupColumn(ui_tr("ctrl.kbm")); ImGui::TableSetupColumn(ui_tr("common.controller"));
	ImGui::PushStyleColor(ImGuiCol_Text, ui::muted); ImGui::TableHeadersRow(); ImGui::PopStyleColor();
	for (int i = 0, n = count(); i < n; i++) {
		const char *a, *k, *p; row(i, &a, &k, &p);
		ImGui::TableNextRow();
		ImGui::TableNextColumn(); ImGui::TextWrapped("%s", a);
		ImGui::TableNextColumn(); ImGui::TextWrapped("%s", k);
		ImGui::TableNextColumn(); ImGui::TextWrapped("%s", p);
	}
	ImGui::EndTable();
}
static int shortcuts_count(void) { return (int)(sizeof g_shortcuts / sizeof g_shortcuts[0]); }
static void shortcuts_row(int i, const char **a, const char **k, const char **p) { *a = ui_tr(g_shortcuts[i][0]); *k = ui_tr(g_shortcuts[i][1]); *p = ui_tr(g_shortcuts[i][2]); }   /* (U12b) key names fall through ui_tr */
static void controls_row_tr(int i, const char **a, const char **k, const char **p) { window_controls_row(i, a, k, p); *a = ui_tr(*a); *k = ui_tr(*k); *p = ui_tr(*p); }   /* (MAP-UI: catalog ids) */
#endif
static int player_pad_type(void); static bool steam_deck(void);   /* (below: the pad in hand, for its own button names) */
/* (Senran v12) the on-screen buttons' rows, shared by Android's Touch section (first on its Controls page)
 * and the desktop Input section (where they always were): mode, size, and the new opacity / layout preset /
 * vibrate. Size, opacity and layout preview live around the menu while this page is open (build_ui). */
static void osb_rows(void) {
	{ static bool show_legend = false;   /* v99: Mobile control legend, any time in Controls */
	  ui::row(ui_tr("ctrl.legend"), ui_tr("ctrl.legend_help"));
	  if (ImGui::Button(ui_tr(show_legend ? "ctrl.legend_hide" : "ctrl.legend_show"), ImVec2(ImGui::GetContentRegionAvail().x, 0))) show_legend = !show_legend;
	  if (show_legend) { ImGui::TextWrapped("%s", ui_tr("ctrl.legend_body"));
	    ImGui::TextWrapped("%s", ui_tr("ctrl.legend_macro"));
	    /* custom macros: actual label + combination per Mobile/Macro mode */
	    static const struct { unsigned bit; const char *name; } mb[] = {
	      {0x100,"L"},{0x200,"R"},{0x8000,"Square"},{0x1000,"Triangle"},{0x2000,"Circle"},{0x4000,"Cross"},
	      {0x10,"Up"},{0x40,"Down"},{0x80,"Left"},{0x20,"Right"},{0x1,"Select"},{0x8,"Start"}};
	    bool any_macro = false;
	    for (const char *mode : {"mobile", "macro"}) for (int i = 0; i < OSB_CUSTOM_N; i++) {
	      char k[64], v[32]; std::snprintf(k, sizeof k, "osb_macro_%s_custom%d", mode, i);
	      unsigned bits = (unsigned)std::strtoul(settings_str(k, "", v, sizeof v), nullptr, 16) & 0xF3F9u;
	      if (!bits) continue;
	      if (!any_macro) { ImGui::TextWrapped("%s", ui_tr("ctrl.legend_macro_yours")); any_macro = true; }
	      char lk[64], lab[32]; std::snprintf(lk, sizeof lk, "osb_label_%s_custom%d", mode, i);
	      settings_str(lk, "", lab, sizeof lab);
	      char combo[160] = ""; size_t cn = 0;
	      for (auto &b : mb) if (bits & b.bit) cn += (size_t)std::snprintf(combo + cn, sizeof combo - cn, "%s%s", cn ? " + " : "", b.name);
	      ImGui::TextWrapped("- %s (%s) = %s", lab[0] ? lab : (i == 0 ? "M1" : i == 1 ? "M2" : i == 2 ? "M3" : i == 3 ? "M4" : i == 4 ? "M5" : i == 5 ? "M6" : i == 6 ? "M7" : "M8"), mode, combo);
	    }
	    if (!any_macro) ImGui::TextWrapped("%s", ui_tr("ctrl.legend_macro_none")); } }
	ui::row(ui_tr("ctrl.osb"),
#ifdef __ANDROID__
		ui_tr("ctrl.osb_help_android"),
#else
		ui_tr("ctrl.osb_help"),
#endif
		note_s("osb"));   /* (UI-01n) */
	{ char t0[48], t1[48], t2[48];
		const char *names[3] = {tr_suf(ui_tr("ctrl.osb_auto"), "##osb", t0, sizeof t0), tr_suf(ui_tr("ctrl.osb_on"), "##osb", t1, sizeof t1), tr_suf(ui_tr("ctrl.osb_off"), "##osb", t2, sizeof t2)};
		char cur[8]; settings_str("osb", "auto", cur, sizeof cur); int v = !strcmp(cur, "on") ? 1 : !strcmp(cur, "off") ? 2 : 0;
		if (ui::segmented(names, 3, &v)) { settings_set_str("osb", v == 1 ? "on" : v == 2 ? "off" : "auto"); save_settings(); } }
	ui::row(ui_tr("ctrl.osb_size"), ui_tr("ctrl.osb_size_help"), note_flt("osb_size", settings_float("osb_size", 1.0)));
	{ static float sz = -1; static int epoch; if (sz < 0 || epoch != g_prefs_epoch) { sz = (float)settings_float("osb_size", 1.0); epoch = g_prefs_epoch; } ImGui::SetNextItemWidth(-FLT_MIN);
	  if (ui::slider_float("##osbs", &sz, 0.75f, 1.5f, "%.2f×")) { settings_set_float("osb_size", sz); save_settings(); } }
	ui::row(ui_tr("ctrl.osb_alpha"), ui_tr("ctrl.osb_alpha_help"), note_flt("osb_alpha", settings_float("osb_alpha", 0.5)));
	{ static float pct = -1; static int epoch; if (pct < 0 || epoch != g_prefs_epoch) { { char av[32]; pct = osb_alpha_parse(settings_str("osb_alpha", "0.5", av, sizeof av)) * 100.0f; } epoch = g_prefs_epoch; } ImGui::SetNextItemWidth(-FLT_MIN);
	  if (ui::slider_float("##osba", &pct, 5.0f, 100.0f, "%.0f%%")) { settings_set_float("osb_alpha", pct / 100.0f); save_settings(); } }
	ui::row(ui_tr("ctrl.osb_touch_mode"), ui_tr("ctrl.osb_touch_mode_help"), note_s("osb_touch_mode"));
	{ char t0[48], t1[48], t2[48], cur[16];
		const char *names[3] = {tr_suf(ui_tr("ctrl.osb_mode_emulator"), "##osbm", t0, sizeof t0), tr_suf(ui_tr("ctrl.osb_mode_macro"), "##osbm", t1, sizeof t1), tr_suf(ui_tr("ctrl.osb_mode_mobile"), "##osbm", t2, sizeof t2)};
		int v = osb_touch_mode_parse(settings_str("osb_touch_mode", "mobile", cur, sizeof cur));
		if (ui::segmented(names, 3, &v)) { settings_set_str("osb_touch_mode", osb_touch_mode_name(v)); save_settings(); } }
	ui::row(ui_tr("ctrl.osb_mobile_dpad"), ui_tr("ctrl.osb_mobile_dpad_help"), note_int("osb_mobile_dpad", settings_int("osb_mobile_dpad", 1)));
	{ bool dp = settings_int("osb_mobile_dpad", 1) != 0; if (ui::toggle("osbdpad", &dp)) { settings_set_int("osb_mobile_dpad", dp ? 1 : 0); save_settings(); } }
	ui::row(ui_tr("ctrl.osb_edit"), ui_tr("ctrl.osb_edit_help"));
	{ char cur[16]; const int mode = osb_touch_mode_parse(settings_str("osb_touch_mode", "mobile", cur, sizeof cur));
	  if (ui::primary_button(ui_tr("ctrl.osb_edit"))) editor_begin(mode); }   /* v109 fullscreen editor */
	{ /* v43 per-button size: selector over the buttons visible in the active mode + one slider */
		char cur[16]; const int mode = osb_touch_mode_parse(settings_str("osb_touch_mode", "mobile", cur, sizeof cur));
		const int preset = mode == OSB_TOUCH_MACRO ? OSB_LAYOUT_MACRO : mode == OSB_TOUCH_MOBILE ? OSB_LAYOUT_MOBILE : osb_layout_preset_parse(settings_str("osb_layout_preset", "standard", cur, sizeof cur));
		OsbLayout L; osb_layout_ex(&L, 2400, 1080, 1.0f, 1, preset);
		window_osb_apply_custom(&L, 2400, 1080, mode);   /* v44: active macro slots join the selector, labels as drawn */
		static int sel = OSB_SQUARE; if (sel < 0 || sel >= OSB_N || L.c[sel].w <= 0) { sel = 0; while (sel < OSB_N && L.c[sel].w <= 0) sel++; }
		ui::row(ui_tr("ctrl.osb_btn_size"), ui_tr("ctrl.osb_btn_size_help"));
		{ FlowRow fl; const char *sel_label = L.c[sel].label[0] ? L.c[sel].label : osb_ctrl_name(sel);
		  fl.button("<"); if (ImGui::Button("<##osbsel")) { do { sel = (sel + OSB_N - 1) % OSB_N; } while (L.c[sel].w <= 0); }
		  fl.text(sel_label); ImGui::TextUnformatted(sel_label);
		  fl.button(">"); if (ImGui::Button(">##osbsel")) { do { sel = (sel + 1) % OSB_N; } while (L.c[sel].w <= 0); } }
		char k[64]; std::snprintf(k, sizeof k, "osb_scale_%s_%s", osb_touch_mode_name(mode), osb_ctrl_name(sel));
		float sc = (float)settings_float(k, 1.0); if (!(sc >= 0.5f)) sc = sc > 0 ? 0.5f : 1.0f; if (sc > 2.0f) sc = 2.0f;
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (sel == OSB_MENU) ImGui::BeginDisabled();   /* the menu button's size stays fixed (its label below still edits) */
		if (ui::slider_float("##osbbuttonsize", &sc, 0.5f, 2.0f, "%.2f\u00d7")) { settings_set_float(k, sc); save_settings(); }
		if (sel == OSB_MENU) ImGui::EndDisabled();
		/* v86: per-button opacity slider back (v49 keys; drawing reads the
		 * apply_custom cache, so no per-frame settings lookup returns) */
		ui::row(ui_tr("ctrl.osb_btn_alpha"), ui_tr("ctrl.osb_btn_alpha_help"));
		{ char ak[64]; osb_alpha_key(ak, sizeof ak, mode, sel);
		  char av[32]; float pct = osb_alpha_parse(settings_str(ak, "1", av, sizeof av)) * 100.0f;
		  ImGui::SetNextItemWidth(-FLT_MIN);
		  if (ui::slider_float("##osbbuttonalpha", &pct, 5.0f, 100.0f, "%.0f%%")) { settings_set_float(ak, pct / 100.0f); save_settings(); } }
		/* v44 edit label: osb_label_<mode>_<name> for the selected button, empty = default label.
		 * Typed text previews live (settings_set_str per change); saved when editing ends. */
		ui::row(ui_tr("ctrl.osb_btn_label"), ui_tr("ctrl.osb_btn_label_help"));
		{ static char lab[32]; static char lab_key[64];
		  char lk[64]; std::snprintf(lk, sizeof lk, "osb_label_%s_%s", osb_touch_mode_name(mode), osb_ctrl_name(sel));
		  if (std::strcmp(lab_key, lk)) { std::snprintf(lab_key, sizeof lab_key, "%s", lk); settings_str(lk, "", lab, sizeof lab); }
		  ImGui::SetNextItemWidth(-FLT_MIN);
		  if (ImGui::InputText("##osblabel", lab, sizeof lab)) settings_set_str(lk, lab);
		  if (ImGui::IsItemDeactivatedAfterEdit()) save_settings(); } }
	{ /* v44 custom macro buttons: up to 8 slots in the active mode, each a combination of Vita
	   * buttons pressed together (osb_macro_<mode>_customN = bits hex, empty = no button).
	   * Position/size/label are the per-button ones above + Edit positions drag, per mode. */
		char cur[16]; const int mode = osb_touch_mode_parse(settings_str("osb_touch_mode", "mobile", cur, sizeof cur));
		static int slot = 0; if (slot < 0 || slot >= OSB_CUSTOM_N) slot = 0;
		int active = 0; unsigned bits_of[OSB_CUSTOM_N];
		for (int n = 0; n < OSB_CUSTOM_N; n++) { char k[64], v[32];
			std::snprintf(k, sizeof k, "osb_macro_%s_custom%d", osb_touch_mode_name(mode), n);
			bits_of[n] = (unsigned)std::strtoul(settings_str(k, "", v, sizeof v), nullptr, 16) & 0xF3F9u;
			if (bits_of[n]) active++; }
		ui::row(ui_tr("ctrl.osb_macro"), ui_tr("ctrl.osb_macro_help"));
		{ FlowRow fl; char head[32]; std::snprintf(head, sizeof head, "%s: %d/8", osb_touch_mode_name(mode), active);
		  fl.text(head); ImGui::TextUnformatted(head);
		  fl.button(ui_tr("ctrl.osb_macro_add"));
		  if (ImGui::Button(ui_tr("ctrl.osb_macro_add"))) { for (int n = 0; n < OSB_CUSTOM_N; n++) if (!bits_of[n]) {
			char k[64]; std::snprintf(k, sizeof k, "osb_macro_%s_custom%d", osb_touch_mode_name(mode), n);
			settings_set_str(k, "100"); save_settings(); slot = n; break; } }   /* new slot starts as L; toggle below */
		  fl.button(ui_tr("ctrl.osb_macro_remove"));
		  if (ImGui::Button(ui_tr("ctrl.osb_macro_remove"))) { char k[64];
			std::snprintf(k, sizeof k, "osb_macro_%s_custom%d", osb_touch_mode_name(mode), slot);
			settings_set_str(k, ""); save_settings(); } }
		{ FlowRow fl; char slot_label[16]; std::snprintf(slot_label, sizeof slot_label, "M%d%s", slot + 1, bits_of[slot] ? "" : " (off)");
		  fl.button("<"); if (ImGui::Button("<##osbmacsel")) slot = (slot + OSB_CUSTOM_N - 1) % OSB_CUSTOM_N;
		  fl.text(slot_label); ImGui::TextUnformatted(slot_label);
		  fl.button(">"); if (ImGui::Button(">##osbmacsel")) slot = (slot + 1) % OSB_CUSTOM_N; }
		static const struct { const char *name; unsigned bit; } mb[12] = {
			{"L", OSB_BIT_L}, {"R", OSB_BIT_R}, {"Square", OSB_BIT_SQUARE}, {"Triangle", OSB_BIT_TRIANGLE},
			{"Circle", OSB_BIT_CIRCLE}, {"Cross", OSB_BIT_CROSS}, {"Up", OSB_BIT_UP}, {"Down", OSB_BIT_DOWN},
			{"Left", OSB_BIT_LEFT}, {"Right", OSB_BIT_RIGHT}, {"Select", OSB_BIT_SELECT}, {"Start", OSB_BIT_START}};
		{ FlowRow fl;   /* v49: wrap by measured width, not a fixed 4 per line (phone column is narrower) */
		  for (int i = 0; i < 12; i++) {
			const bool on = (bits_of[slot] & mb[i].bit) != 0;
			char id[32]; std::snprintf(id, sizeof id, "%s%s##osbmac%d", on ? "[x] " : "[ ] ", mb[i].name, i);
			fl.button(id);
			if (on) ImGui::PushStyleColor(ImGuiCol_Button, ui::accent);
			if (ImGui::Button(id)) { unsigned nb = bits_of[slot] ^ mb[i].bit; char k[64], v[16];
				std::snprintf(k, sizeof k, "osb_macro_%s_custom%d", osb_touch_mode_name(mode), slot);
				if (nb) { std::snprintf(v, sizeof v, "%x", nb); settings_set_str(k, v); } else settings_set_str(k, "");
				save_settings(); }
			if (on) ImGui::PopStyleColor();
		  } } }
	{ /* v123 macro step delay: Frantic R -> Triangle, Aerial R -> Circle,
	   * default 300 ms, 0 = simultaneous as before; window.c reads it as
	   * the menu closes (osb_reload) and logs the applied value. */
		static float mdv; static int mdepoch = -1;
		if (mdepoch != g_prefs_epoch) { char mv[32]; mdv = (float)osb_macro_delay_parse(settings_str("macro_step_delay_ms", "300", mv, sizeof mv)); mdepoch = g_prefs_epoch; }
		ui::row(ui_tr("ctrl.macro_step_delay"), ui_tr("ctrl.macro_step_delay_help"), note_int("macro_step_delay_ms", (long long)mdv));
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ui::slider_float("##macrodelay", &mdv, 0.0f, 1000.0f, "%.0f ms")) { settings_set_int("macro_step_delay_ms", osb_macro_delay_clamp((int)(mdv + 0.5f))); save_settings(); } }
	ui::row(ui_tr("ctrl.vita_touch"), ui_tr("ctrl.vita_touch_help"), note_int("vita_touch", settings_int("vita_touch", 1)));
	{ bool vt = settings_int("vita_touch", 1) != 0; if (ui::toggle("vtouch", &vt)) { settings_set_int("vita_touch", vt ? 1 : 0); save_settings(); } }
	ui::row(ui_tr("ctrl.osb_vibrate"), ui_tr("ctrl.osb_vibrate_help"), note_int("osb_vibrate", settings_int("osb_vibrate", 0)));
	{ bool vib = settings_int("osb_vibrate", 0) != 0; if (ui::toggle("osbv", &vib)) { settings_set_int("osb_vibrate", vib ? 1 : 0); save_settings(); } }
}
static void pad_device_row(void) {
	ui::row(ui_tr("ctrl.pad_device"), ui_tr("ctrl.pad_device_help"), note_s("pad_device"));   /* (UI-02b: the game switches as the menu closes) */
	device_choice("pd", "pad_device", pad_list());
}
static void shoulder_row(void) {
	ui::row(ui_tr("ctrl.shoulder"), ui_tr("ctrl.shoulder_help"), note_s("shoulder_buttons"));
	{ char t0[48], t1[48];
		const char *names[2] = {tr_suf(ui_tr("ctrl.shoulder_trig"), "##sb", t0, sizeof t0), tr_suf(ui_tr("ctrl.shoulder_bump"), "##sb", t1, sizeof t1)};
		char cur[16]; int v = !strcmp(settings_str("shoulder_buttons", "triggers", cur, sizeof cur), "bumpers");
		if (ui::segmented(names, 2, &v)) { settings_set_str("shoulder_buttons", v ? "bumpers" : "triggers"); save_settings(); } }
}
static void touch_speed_row(void) {
	ui::row(ui_tr("ctrl.touch_speed"), ui_tr("ctrl.touch_speed_help"), note_flt("touch_cursor_speed", settings_float("touch_cursor_speed", 1.0)));
	ImGui::SetNextItemWidth(-FLT_MIN); if (ui::slider_float("##tcs", &P.tcs, 0.25f, 3.0f, "%.2f×")) set_tcs(P.tcs);
}
static void sticks_section(void) {
#ifdef __ANDROID__
	section_label(ui_tr("ctrl.sticks_android"));   /* (v12: the same settings drive the touch sticks -- window.c reads them as the menu closes) */
#else
	section_label(ui_tr("ctrl.sticks"));   /* (UI-04b: each stick's sensitivity and dead zone -- window.c reads them as the menu closes) */
#endif
	if (ui::rows_begin("sticks")) {
		static const char *const keys[4] = {"stick_l_sens", "stick_l_dead", "stick_r_sens", "stick_r_dead"};
#ifdef __ANDROID__
		static const char *const names[4] = {"ctrl.stick_l_sens_android", "ctrl.stick_l_dead_android", "ctrl.stick_r_sens_android", "ctrl.stick_r_dead_android"};
#else
		static const char *const names[4] = {"ctrl.stick_l_sens", "ctrl.stick_l_dead", "ctrl.stick_r_sens", "ctrl.stick_r_dead"};
#endif
		static float val[4]; static int epoch = -1;
		if (epoch != g_prefs_epoch) { for (int i = 0; i < 4; i++) val[i] = (float)settings_float(keys[i], i & 1 ? 0.0 : 1.0) * (i & 1 ? 100.0f : 1.0f); epoch = g_prefs_epoch; }
		for (int i = 0; i < 4; i++) {
			const bool dead = i & 1;
			ui::row(ui_tr(names[i]), ui_tr(
#ifdef __ANDROID__
				dead ? "ctrl.stick_dead_help_android" : "ctrl.stick_sens_help_android"
#else
				dead ? "ctrl.stick_dead_help" : "ctrl.stick_sens_help"
#endif
			), note_flt(keys[i], settings_float(keys[i], dead ? 0.0 : 1.0)));
			char id[16]; std::snprintf(id, sizeof id, "##stk%d", i);
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (dead ? ui::slider_float(id, &val[i], 0.0f, 50.0f, "%.0f%%")   /* v84: 0-50% */ : ui::slider_float(id, &val[i], 0.5f, 2.0f, "%.2f×")) {
				settings_set_float(keys[i], dead ? val[i] / 100.0f : val[i]); save_settings();
			}
		}
		{ /* v83 camera swipe sensitivity (Macro/Mobile only) */
			static float camv; static int camepoch = -1;
			if (camepoch != g_prefs_epoch) { camv = (float)settings_float("camera_sens", 100.0); camepoch = g_prefs_epoch; }
			ui::row(ui_tr("ctrl.camera_sens"), ui_tr("ctrl.camera_sens_help"), note_int("camera_sens", (long long)settings_float("camera_sens", 100.0)));
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ui::slider_float("##camsens", &camv, 25.0f, 300.0f, "%.0f%%")) { settings_set_float("camera_sens", camv); save_settings(); }
		}
		{ /* v108 camera swipe area: full screen default, legacy right-side boxed choice */
			ui::row(ui_tr("ctrl.camera_area"), ui_tr("ctrl.camera_area_help"), note_s("camera_area"));
			char t0[48], t1[48];
			const char *names[2] = {tr_suf(ui_tr("ctrl.camera_area_full"), "##camarea", t0, sizeof t0),
			                        tr_suf(ui_tr("ctrl.camera_area_right"), "##camarea", t1, sizeof t1)};
			char cur[16]; int v = !strcmp(settings_str("camera_area", "full", cur, sizeof cur), "right");
			if (ui::segmented(names, 2, &v)) { settings_set_str("camera_area", v ? "right" : "full"); save_settings(); }
		}
		{ /* v109 analog-base follow limit, separate from stick deadzone above */
			ui::row(ui_tr("ctrl.analog_follow"), ui_tr("ctrl.analog_follow_help"), note_s("analog_follow"));
			char t0[48], t1[48], t2[48];
			const char *names[3] = {tr_suf(ui_tr("ctrl.analog_fixed"), "##anaf", t0, sizeof t0),
			                        tr_suf(ui_tr("ctrl.analog_radius"), "##anaf", t1, sizeof t1),
			                        tr_suf(ui_tr("ctrl.analog_free"), "##anaf", t2, sizeof t2)};
			char cur[16]; int v = osb_analog_follow_parse(settings_str("analog_follow", "fixed", cur, sizeof cur));
			if (ui::segmented(names, 3, &v)) { settings_set_str("analog_follow", osb_analog_follow_name(v)); save_settings(); }
		}
		ui::rows_end();
	}
}
static void motion_section(void) {
	section_label(ui_tr("ctrl.motion"));
	if (ui::rows_begin("motion")) {
		ui::row(ui_tr("ctrl.gyro"), window_gyro_present() ? ui_tr("ctrl.gyro_present") : ui_tr("ctrl.gyro_absent"), note_int("gyro", P.gyro));
		{ bool on = P.gyro != 0; if (ui::toggle("gy", &on)) set_gyro(on); }
		ui::row(ui_tr("ctrl.gyro_pose"), ui_tr("ctrl.gyro_pose_help"), note_s("gyro_pose"));
		{ char t0[48], t1[48];
			const char *names[2] = {tr_suf(ui_tr("ctrl.gyro_upright"), "##gp", t0, sizeof t0), tr_suf(ui_tr("ctrl.gyro_flat"), "##gp", t1, sizeof t1)};
			int v = P.gyro_flat ? 1 : 0; if (ui::segmented(names, 2, &v)) set_gyro_pose(v); }
		ui::row(ui_tr("ctrl.gyro_sens"), ui_tr("ctrl.gyro_sens_help"), note_flt("gyro_sens", settings_float("gyro_sens", 1.0)));
		ImGui::SetNextItemWidth(-FLT_MIN); if (ui::slider_float("##gs", &P.gyro_sens, 0.25f, 3.0f, "%.2f×")) set_gyro_sens(P.gyro_sens);
		ui::row(ui_tr("ctrl.recentre"), ui_tr("ctrl.recentre_help"));
		if (ImGui::Button(ui_tr("ctrl.recentre_btn"))) motion_recenter();
		ui::row(ui_tr("ctrl.camera"), ui_tr("ctrl.camera_help"), note_s("camera"));
		{	static const char *const ids[3] = {"light", "webcam", "dark"}; char t0[48], t1[48], t2[48];
			const char *names[3] = {tr_suf(ui_tr("ctrl.cam_lamp"), "##cam", t0, sizeof t0), tr_suf(ui_tr("ctrl.cam_webcam"), "##cam", t1, sizeof t1),
			                        tr_suf(ui_tr("ctrl.cam_dark"), "##cam", t2, sizeof t2)};
			char cur[16]; settings_str("camera", "light", cur, sizeof cur);
			int v = 0; for (int i = 0; i < 3; i++) if (!strcmp(cur, ids[i])) v = i;
			if (ui::segmented(names, 3, &v)) { settings_set_str("camera", ids[v]); save_settings(); }
			if (v == 0) { bool lit = camera_light() != 0; FlowRow fl; fl.text(ui_tr("ctrl.cam_lamp_lbl")); ImGui::TextDisabled("%s", ui_tr("ctrl.cam_lamp_lbl")); fl.place(ImGui::GetFrameHeight() * 2.2f); if (ui::toggle("lamp", &lit)) camera_light_set(lit ? 1 : 0); }
			if (v == 1) { ImGui::TextDisabled("%s", ui_tr("ctrl.cam_device")); device_choice("cd", "camera_device", camera_list()); }   /* (UI-02b) */
		}
		ui::rows_end();
	}
}
#ifndef __ANDROID__
static void kb_binds_table(void) {
	section_label(ui_tr("ctrl.keys"));
	if (ImGui::BeginTable("kbbinds", 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
		ImGui::TableSetupColumn(ui_tr("ctrl.vita_button")); ImGui::TableSetupColumn(ui_tr("ctrl.key")); ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
		ImGui::PushStyleColor(ImGuiCol_Text, ui::muted); ImGui::TableHeadersRow(); ImGui::PopStyleColor();
		for (int i = 0, n = window_kb_count(); i < n; i++) {
			if (!i || strcmp(window_kb_group(i), window_kb_group(i - 1))) {   /* (KB-MAP) a heading per group: Left stick, Right stick, D-pad, ... */
				ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextColored(ui::accent, "%s", ui_tr(window_kb_group(i)));
			}
			ImGui::TableNextRow();
			ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(ui_tr(window_kb_label(i)));
			ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding();
			const char *k = window_kb_key_name(i);
			if (g_rebind == i) ImGui::TextColored(ui::accent, "%s", ui_tr("ctrl.press_key")); else ui::chip(k && *k ? k : ui_tr("ctrl.none"), ui::text);
			ImGui::TableNextColumn(); ImGui::PushID(i); if (ImGui::Button(ui_tr("ctrl.change"))) g_rebind = i; ImGui::PopID();
		}
		ImGui::EndTable();
	}
	if (ImGui::Button(ui_tr("ctrl.reset_keys"))) { window_kb_reset(); g_rebind = -1; }
}
#endif
static void pad_binds_table(void) {
	section_label(ui_tr("ctrl.pad"));   /* (U11) the pad -> Vita bindings, a Change/Reset like the keys */
	if (ImGui::BeginTable("padbinds", 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
		ImGui::TableSetupColumn(ui_tr("ctrl.vita_button")); ImGui::TableSetupColumn(ui_tr("ctrl.button")); ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
		ImGui::PushStyleColor(ImGuiCol_Text, ui::muted); ImGui::TableHeadersRow(); ImGui::PopStyleColor();
		/* (MAP-UI) "Vita button -> the button on your controller", grouped (pad_rows.h), each controller button by the name
		 * printed on this pad (LT, LB, A -- or L2, L1, Cross on a PlayStation pad) */
		const int fam = pad_family(SDL_HasGamepad() ? player_pad_type() : -1, steam_deck());
		for (int k = 0, n = window_pad_count(); k < n; k++) {
			const int i = window_pad_order(k);
			if (!k || strcmp(window_pad_group(i), window_pad_group(window_pad_order(k - 1)))) {
				ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextColored(ui::accent, "%s", ui_tr(window_pad_group(i)));
				const char *note = !strcmp(window_pad_group(i), "grp.pstv") ? "grp.pstv_help" : !strcmp(window_pad_group(i), "grp.touch") ? "grp.touch_help" : nullptr;
				if (note) {   /* (what the touch cursor's and the PS TV's own rows are for -- MAP-TOUCH) */
					ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::PushStyleColor(ImGuiCol_Text, ui::muted); ImGui::TextWrapped("%s", ui_tr(note)); ImGui::PopStyleColor();
				}
			}
			ImGui::TableNextRow();
			ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(ui_tr(window_pad_label(i)));
			ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding();
			const char *nm = pad_phys_label(fam, window_pad_button_name(i));
			const char *k2 = !strncmp(nm, "btn.", 4) ? ui_tr(nm) : nm;
			if (g_pad_rebind == i) ImGui::TextColored(ui::accent, "%s", ui_tr("ctrl.press_pad")); else ui::chip(k2, ui::text);
			ImGui::TableNextColumn(); ImGui::PushID(1000 + i); if (ImGui::Button(ui_tr("ctrl.change"))) g_pad_rebind = i; ImGui::PopID();
		}
		ImGui::EndTable();
	}
	if (ImGui::Button(ui_tr("ctrl.reset_pad"))) { window_pad_reset(); g_pad_rebind = -1; }
}
static void page_controls(void) {
	prefs_load();
#ifdef __ANDROID__
	/* (Senran v12) Android is touch-first: the on-screen buttons, then the sticks (controller & touch), the
	 * controller (device, shoulders, touch cursor, button mapping), then motion. No keyboard/mouse rows, no
	 * keyboard table, no reference/shortcuts tables -- none of that is on the phone. */
	section_label(ui_tr("ctrl.touch_section"));
	if (ui::rows_begin("touch")) {
		osb_rows();
		ui::rows_end();
	}
	sticks_section();   /* v109: pad/gyro/camera rows hidden on phone (saved values kept, desktop unchanged) */
#else
	section_label(ui_tr("ctrl.input"));
	if (ui::rows_begin("input")) {
		ui::row(ui_tr("ctrl.play_with"), window_kbm_active() ? ui_tr("ctrl.play_with_kbm") : ui_tr("ctrl.play_with_pad"), note_s("input_mode"));
		{	static const char *const ids[3] = {"auto", "pad", "kbm"}; char t0[48], t1[48], t2[48];
			const char *names[3] = {tr_suf(ui_tr("ctrl.in_auto"), "##in", t0, sizeof t0), tr_suf(ui_tr("common.controller"), "##in", t1, sizeof t1),
			                        tr_suf(ui_tr("ctrl.in_kbm"), "##in", t2, sizeof t2)};
			char cur[8]; settings_str("input_mode", "auto", cur, sizeof cur);
			int v = 0; for (int i = 0; i < 3; i++) if (!strcmp(cur, ids[i])) v = i;
			if (ui::segmented(names, 3, &v)) { settings_set_str("input_mode", ids[v]); save_settings(); }
		}
		pad_device_row();
		ui::row(ui_tr("ctrl.mouse_look"), ui_tr("ctrl.mouse_look_help"), note_int("mouse_look", settings_int("mouse_look", 1)));
		{ bool look = settings_int("mouse_look", 1) != 0; if (ui::toggle("ml", &look)) { settings_set_int("mouse_look", look ? 1 : 0); save_settings(); } }
		ui::row(ui_tr("ctrl.mouse_aim"), ui_tr("ctrl.mouse_aim_help"), note_int("raw_look", window_raw_look()));
		{ char t0[48], t1[48];
			const char *names[2] = {tr_suf(ui_tr("ctrl.aim_direct"), "##ma", t0, sizeof t0), tr_suf(ui_tr("ctrl.aim_stick"), "##ma", t1, sizeof t1)};
			int v = window_raw_look() ? 0 : 1; if (ui::segmented(names, 2, &v)) window_set_raw_look(v == 0); }
		ui::row(ui_tr("ctrl.mouse_sens"), ui_tr("ctrl.mouse_sens_help"), note_flt("mouse_sens", settings_float("mouse_sens", 1.0)));
		{ static float sens = -1; static int epoch; if (sens < 0 || epoch != g_prefs_epoch) { sens = (float)settings_float("mouse_sens", 1.0); epoch = g_prefs_epoch; } ImGui::SetNextItemWidth(-FLT_MIN);
		  if (ui::slider_float("##ms", &sens, 0.1f, 5.0f, "%.2f×", ImGuiSliderFlags_Logarithmic)) { settings_set_float("mouse_sens", sens); save_settings(); } }
		ui::row(ui_tr("ctrl.mouse_invert"), ui_tr("ctrl.mouse_invert_help"), note_int("mouse_invert", settings_int("mouse_invert", 0)));
		{ bool inv = settings_int("mouse_invert", 0) != 0; if (ui::toggle("mi", &inv)) { settings_set_int("mouse_invert", inv ? 1 : 0); save_settings(); } }
		shoulder_row();
		touch_speed_row();
		osb_rows();
		ui::rows_end();
	}
	sticks_section();
	motion_section();
	kb_binds_table();
	pad_binds_table();
	section_label(ui_tr("ctrl.game_controls"));
	reference_table("controls", window_controls_count, controls_row_tr);
	section_label(ui_tr("ctrl.shortcuts"));
	reference_table("shortcuts", shortcuts_count, shortcuts_row);
#endif
}
/* the version line the menu's header and About draw: "Nativ <tools version> · <title id> <game version>" with every
 * empty part skipped (missing env -> nothing, never "unknown") */
static void version_line(char *out, size_t n) {
	const char *tv = std::getenv("RECOMP_TOOLS_VERSION"), *tid = std::getenv("RECOMP_TITLE"), *gv = std::getenv("RECOMP_GAME_VERSION");
	char right[96] = "";
	if (tid && *tid) snprintf(right, sizeof right, "%s", tid);
	if (gv && *gv) snprintf(right + strlen(right), sizeof right - strlen(right), "%s%s", right[0] ? " " : "", gv);
	out[0] = 0;
	if (tv && *tv) snprintf(out, n, "Nativ %s", tv);
	if (right[0]) snprintf(out + strlen(out), n - strlen(out), "%s%s", out[0] ? " · " : "", right);
}
static void page_help(void) {
	section_label(ui_tr("sec.help_lang"));
	if (ui::rows_begin("lang")) {   /* (U12b) the language row: menu_lang, applied live (flag icons would need glyphs the font range excludes) */
		ui::row(ui_tr("set.lang"), ui_tr("set.lang_help"), note_s("menu_lang", ui_tr("mark.default")));
		{	char t0[48], cur[8]; static const char *const ids[4] = {"auto", "en", "id", "de"};   /* v80: Indonesia back (v57 bisect root cause was fiber_unregister, v67) */
			const char *names[4] = {tr_suf(ui_tr("set.lang_auto"), "##lang", t0, sizeof t0), "English##lang", "Indonesia##lang", "Deutsch##lang"};
			settings_str("menu_lang", "auto", cur, sizeof cur);
			int v = 0; for (int i = 0; i < 4; i++) if (!strcmp(cur, ids[i])) v = i;
			if (ui::segmented(names, 4, &v)) { settings_set_str("menu_lang", ids[v]); save_settings(); ui_text_lang_load(ids[v], g_sys_locale[0] ? g_sys_locale : NULL); }
		}
		ui::rows_end();
	}
	section_label(ui_tr("sec.help_info"));
#ifndef __ANDROID__
	section_label(ui_tr("ctrl.shortcuts"));
	reference_table("shortcuts", shortcuts_count, shortcuts_row);
#endif
	section_label(ui_tr("help.about"));
	{	ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.2f));
		ImVec2 p = ImGui::GetCursorScreenPos(); const float h = ImGui::GetFontSize() * 1.5f;
		ImGui::Dummy(ImVec2(ui::wordmark(ImGui::GetWindowDrawList(), p, h), h));
	}
	ImGui::TextWrapped("%s", ui_tr("help.about.body"));
	const char *title = std::getenv("RECOMP_TITLE");
	int v = SDL_GetVersion();
	ImGui::TextDisabled("%s  ·  Dear ImGui %s  ·  SDL %d.%d.%d", title && *title ? title : ui_tr("help.unknown_title"), IMGUI_VERSION, SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v));
	{	char line[192]; version_line(line, sizeof line); if (*line) ImGui::TextDisabled("%s", line); }   /* (U4) */
	ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.3f));
	ui::muted_wrapped(ui_tr(
#ifdef __ANDROID__
		"help.bar_hint_android"
#else
		"help.bar_hint"
#endif
	));
	{	static double copied_until;   /* "Copied" shows for 2 s next to the button (U5) */
		if (ImGui::Button(ui_tr("help.copy_sysinfo"))) {
			MetricsSnapshot m; metrics_snapshot(&m);
			char ver[192], sdl[32], cwd[1024];
			version_line(ver, sizeof ver);
			int sv = SDL_GetVersion(); snprintf(sdl, sizeof sdl, "%d.%d.%d", SDL_VERSIONNUM_MAJOR(sv), SDL_VERSIONNUM_MINOR(sv), SDL_VERSIONNUM_MICRO(sv));
			uint32_t w = 0, h = 0; window_pixel_size(&w, &h);
			SysInfo si; memset(&si, 0, sizeof si);
			si.versions = ver; si.platform = SDL_GetPlatform(); si.sdl_version = sdl;
			si.cpu = m.cpu_name; si.gpu = m.gpu_name;
			si.win_w = (int)w; si.win_h = (int)h;
			si.render_scale = (float)settings_float("render_scale", 1.0);
			si.present_mode = window_present_mode();
			si.frame_rate = fr_setting_for(settings_int("frame_rate", 30), settings_own_has("frame_rate"), display_frame_rates_fast());
			cwd[0] = 0; if (char *d = SDL_GetCurrentDirectory()) { snprintf(cwd, sizeof cwd, "%s", d); SDL_free(d); }
			si.log_dir = cwd;
			si.home = getenv("USERPROFILE"); if (!si.home || !*si.home) si.home = getenv("HOME");   /* cmd_report's ~ rule */
			char text[2048];
			sysinfo_text(text, sizeof text, &si);
			SDL_SetClipboardText(text);
			copied_until = ImGui::GetTime() + 2.0;
		}
		if (copied_until > ImGui::GetTime()) { ImGui::SameLine(); ImGui::TextDisabled("%s", ui_tr("help.copied")); }
		ImGui::SameLine();
		if (ImGui::Button(ui_tr("help.open_log"))) {   /* hub.cpp's open_folder pattern */
			char d[1024], url[1200];
			d[0] = 0; if (char *c = SDL_GetCurrentDirectory()) { snprintf(d, sizeof d, "%s", c); SDL_free(c); }
			for (char *p = d; *p; p++) if (*p == '\\') *p = '/';
#ifdef _WIN32
			snprintf(url, sizeof url, "file:///%s", d);
#else
			snprintf(url, sizeof url, "file://%s", d);
#endif
			SDL_OpenURL(url);
		}
	}
	/* Senran v84: build reference + background credit, tappable (browser).
	 * Launcher SYSTEM carries the same rows; Naliylul credit stays
	 * at the very bottom there (v132). */
	if (ImGui::Button(ui_tr("help.build_ref"))) SDL_OpenURL("https://github.com/Luufen/nativ-SP");
	if (ImGui::Button(ui_tr("help.background_credit"))) SDL_OpenURL("https://steamcommunity.com/sharedfiles/filedetails/?id=1778727751");
	ui::muted_wrapped(ui_tr("help.bug_hint"));
	if (ImGui::Button(ui_tr("help.reset_all"))) ImGui::OpenPopup(ui_tr("help.reset_all"));   /* (U6: confirmed below) */
	if ((g_modal_open = ImGui::BeginPopupModal(ui_tr("help.reset_all"), nullptr, ImGuiWindowFlags_AlwaysAutoResize))) {
		ImGui::TextWrapped("%s", ui_tr("help.reset_all_help"));
		if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();   /* Cancel is the focused button first */
		if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight)) ImGui::CloseCurrentPopup();   /* B/Esc = Cancel (window.c leaves Esc to a modal) */
		if (ImGui::Button(ui_tr("common.cancel"))) ImGui::CloseCurrentPopup();
		ImGui::SameLine();
		if (ImGui::Button(ui_tr("help.reset_btn"))) {
			hud_edit_cancel();   /* (Senran v12) a reset drops the HUD keys too: no dragged position re-saved over it */
			if (!settings_reset_all(settings_default_keep)) overlay_toast(ui_tr("help.not_saved"), 3.0);   /* the one keep list (settings.c): saves and the server know the player by these */
			metrics_osd_set(hud_display_on() ? 2 : 0); g_hud_osd_seen = metrics_osd_level();   /* back to the env/default master */
			g_prefs_epoch++; P.loaded = false; prefs_load();   /* the pages re-read the way the menu does on open */
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
}

/* ---- the full menu (build_ui): a panel over the paused, dimmed game -- the game's name and a Paused chip, the
 * sections down the side, the page, and Resume / Capture / Quit at the foot */
enum { TAB_DISPLAY, TAB_PERF, TAB_GAME, TAB_CONTROLS, TAB_HELP, TAB_N };
static const char *const g_tab_names[TAB_N] = {"Display", "Performance", "Game", "Controls", "Help"};   /* (U12b: English names -- the dump's page selector matches them (:1656); the UI shows the catalog) */
static const char *const g_tab_ids[TAB_N] = {"nav.display", "nav.performance", "nav.game", "nav.controls", "nav.help"};
static const char *const g_tab_blurbs[TAB_N] = {"Resolution, picture and image quality", "Frame rate and on-screen stats",
	"Frame rate, view and detail options, volume", "Keyboard, mouse, controller, gyro and camera", "Shortcuts and about"};
static const char *const g_tab_blurb_ids[TAB_N] = {"blurb.display", "blurb.performance", "blurb.game", "blurb.controls", "blurb.help"};
static int g_select_tab = -1;   /* the bar asked for this page (open_page): selected on the menu's next frame, then -1 */
static bool g_fb_want_top;      /* Free Battle panel dibuka dari wireless lobby: Game page mulai dari atas */
static int g_section = TAB_DISPLAY;
static void open_page(int tab) { g_select_tab = tab; overlay_open(); }
static void build_osb(ImDrawList *dl, bool preview = false);   /* (below: the on-screen buttons; preview: the Controls page's live look) */
/* Senran v14 (menu scroll on touch): drag anywhere on the page to scroll, with momentum.
 * ImGui only scrolls by wheel/scrollbar, and the scrollbar was a thin target; a vertical drag
 * starting on a slider used to fight the slider. A mostly-vertical drag past a small threshold
 * takes over (the active item is cancelled, so sliders keep horizontal drags and taps still
 * click); release keeps the finger's velocity, decaying. The scrollbar zone itself is left to
 * ImGui's own (now wide) scrollbar. Called after the page children are built, with the windows
 * that may scroll; the scroll applies next frame, which is how ImGui scroll always lands. */
static float g_menu_page_top;   /* the page child's top edge: the HUD preview stays below it */
/* v80: scroll state at file scope so a tab switch can cancel momentum outright
 * (a fling on Display must not keep scrolling Controls). */
static ImGuiWindow *g_scroll_target; static float g_scroll_vel;
static void menu_scroll_cancel(void) { g_scroll_target = nullptr; g_scroll_vel = 0; }
static void menu_touch_scroll(ImGuiWindow *const *hits, ImGuiWindow *const *tgts, int nwins) {   /* v80: hit rect -> scroll target (help pane drags the rows) */
	/* v148: drag yang mulai di popup combo stage milik popup; panggilan
	 * halaman sesudahnya tidak boleh merebut target ke halaman belakang. */
	if (g_scroll_target && (g_scroll_target->Flags & ImGuiWindowFlags_Popup)) {
		bool mine = false;
		for (int i = 0; i < nwins; i++) if (tgts[i] == g_scroll_target) mine = true;
		if (!mine) return;
	}
	ImGuiIO &io = ImGui::GetIO();
	static ImVec2 press; static float start_scroll, last_y; static bool down, scrolling;
	ImGuiWindow *&target = g_scroll_target; float &vel_y = g_scroll_vel;
	const float dt = io.DeltaTime > 0 ? io.DeltaTime : 1.0f / 60.0f;
	if (io.MouseClicked[0] && !g_modal_open) {
		down = true; scrolling = false; target = nullptr; vel_y = 0;
		for (int i = 0; i < nwins; i++) {
			ImGuiWindow *w = hits[i], *t = tgts[i]; if (!w || !t) continue;
			const ImVec2 p0 = w->Pos, p1(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y);
			const float sb = (w == t) ? ImGui::GetStyle().ScrollbarSize : 0;   /* help pane: whole pane drags */
			if (io.MousePos.x >= p0.x && io.MousePos.x < p1.x - sb
			    && io.MousePos.y >= p0.y && io.MousePos.y < p1.y && t->ScrollMax.y > 0) {
				target = t; press = io.MousePos; start_scroll = t->Scroll.y; last_y = io.MousePos.y; break;
			}
		}
	}
	if (down && target && io.MouseDown[0]) {
		const float dx = io.MousePos.x - press.x, dy = io.MousePos.y - press.y;
		if (!scrolling && fabsf(dy) > ImGui::GetFontSize() * 0.9f && fabsf(dy) > fabsf(dx) * 1.2f) {   /* v80: threshold in em, scales with the UI */
			scrolling = true; ImGui::ClearActiveID();   /* a slider under the finger lets go: this is a scroll */
		}
		if (scrolling) {
			ImGui::SetScrollY(target, ImClamp(start_scroll - dy, 0.0f, target->ScrollMax.y));
			const float v = (io.MousePos.y - last_y) / dt;
			vel_y = vel_y * 0.7f + v * 0.3f;
		}
		last_y = io.MousePos.y;
	}
	if (down && !io.MouseDown[0]) { down = false; if (!scrolling) target = nullptr; }
	{ bool alive = false; for (int i = 0; i < nwins; i++) if (tgts[i] == target) alive = true; if (!alive) menu_scroll_cancel(); }
	if (!down && target && fabsf(vel_y) > 25.0f) {   /* momentum */
		const float y = ImClamp(target->Scroll.y - vel_y * dt, 0.0f, target->ScrollMax.y);
		ImGui::SetScrollY(target, y);
		vel_y *= expf(-3.0f * dt);
		if (y <= 0 || y >= target->ScrollMax.y) vel_y = 0;
	} else if (!down) target = nullptr;
}
static void hud_preview_draw(void);   /* (Senran v12, below: the Performance page's live HUD preview + position edit) */
static bool touch_screen_present(void);   /* (below) */
static void build_ui(void) {
	skin_register();
	if (g_editor_fs) { build_editor(); return; }   /* v109 fullscreen layout editor */
	ImGuiIO &io = ImGui::GetIO();
	const float em = ImGui::GetFontSize();
	if (g_select_tab >= 0) { g_section = g_select_tab; g_select_tab = -1; }
	hud_sync_external();   /* (Senran v12) an F1 toggle since the last frame persists as hud_display */
	/* v111 (Nelliel): no backdrop at all behind the settings panel -- the
	 * paused game stays fully visible around it; only the panel itself is
	 * semi-opaque (below), so its text stays readable over any scene. */
	/* (Senran v12) the Controls page previews the on-screen buttons around the menu, live from the settings
	 * being edited (size / opacity / layout), on a device with a touch screen; the panel covers the middle,
	 * the buttons sit at the edges where they play. Shown for the preview whatever "osb" says. */
	if (g_section == TAB_CONTROLS && touch_screen_present()) build_osb(ImGui::GetBackgroundDrawList(), true);
	/* (U10) a window at least 70 em wide -- the U2 scale makes that per-aspect, not per-resolution (16:9 is 85 em
	 * at every size, 960x544 is 64 em) -- gets the two-pane page: rows left, the hovered row's help right, in a
	 * wider menu that holds both; below it the rows keep their one-line help */
	/* v99 Nelliel direction: inline description under each setting on ALL
	 * devices (like T612/G80), no right-side description panel even on
	 * 2400x1080. Content/language/scroll unchanged; legend rows inline too. */
	const bool two_pane = false; (void)em;
	ui::two_pane = two_pane;
	{ /* v99 layout diagnosis: breakpoint is logical width (px/em); em grows
	   * with height and display content scale, so a 2340x1080 phone with a
	   * high density can be inline while 2400x1080 lower-density is two-pane.
	   * Inline is kept when cramped (help under each row), never forced. */
	  static int last_layout = -1; const int layout_key = (two_pane ? 1 : 0) | ((int)io.DisplaySize.x << 1) | ((int)io.DisplaySize.y << 13);
	  if (layout_key != last_layout) { last_layout = layout_key;
	    std::fprintf(stderr, "    ui layout v99: window %.0fx%.0f em %.1f logical %.1f em two-pane %d (threshold 70 em)\n",
	                 io.DisplaySize.x, io.DisplaySize.y, em, io.DisplaySize.x / em, two_pane ? 1 : 0); } }
	const float wcap = (two_pane ? 76 : 64) * em;   /* v111: wider panel, controls fit one line */
	const float W = io.DisplaySize.x - 1.2f * em < wcap ? io.DisplaySize.x - 1.2f * em : wcap;
	/* v80: landscape (phone) panel uses nearly the full height -- more rows
	 * visible, less scrolling; portrait/desktop keep the old cap. */
	const bool landscape = io.DisplaySize.x > io.DisplaySize.y;
	const float hcap = (landscape ? 44 : 38) * em;
	const float H = io.DisplaySize.y - (landscape ? 0.8f : 2) * em < hcap ? io.DisplaySize.y - (landscape ? 0.8f : 2) * em : hcap;
	{	/* v109 brown panel tile + gold frame under the menu window */
		ImDrawList *bgdl = ImGui::GetBackgroundDrawList();
		const ImVec2 p0(io.DisplaySize.x * 0.5f - W * 0.5f, io.DisplaySize.y * 0.5f - H * 0.5f);
		const ImVec2 p1(p0.x + W, p0.y + H);
		bgdl->AddRectFilled(p0, p1, ui::u32(ui::surface, 0.86f), em * 0.5f);   /* v111 semi-opaque panel */
		skin_tile(bgdl, SKIN_PANEL, p0, p1, W * 0.45f, IM_COL32(255, 255, 255, 128));
		bgdl->AddRect(p0, p1, ui::u32(ui::accent, 0.9f), em * 0.5f, 0, 2.0f);
		skin_panel_frame(bgdl, p0, p1, em);   /* v110 corners/rope/edge/ribbon */
	}
	ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(W, H), ImGuiCond_Always);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, ui::with_alpha(ui::surface, 0.30f));   /* v111: panel tile + a hint of game show through */
	ImGui::Begin("##menu", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
	ImGui::PopStyleColor();
	/* header: the game, Paused, Resume */
	{	const char *name = std::getenv("RECOMP_GAME_NAME"); if (!name || !*name) name = std::getenv("RECOMP_TITLE"); if (!name || !*name) name = "Project Nativ";
		const char *resume = ui_tr("header.resume"), *paused = ui_tr("header.paused");
		/* v111: header widths from the plate pad rule, so the Resume plate
		 * is never narrower than its label + ornament inset (v110 clipped
		 * Lanjut), and the title guard reserves chip + plate exactly. */
		const float rw = ui::plate_width(resume) + em * 1.5f;   /* v114: flower ornaments inside Resume plate */
		const float chip_w = ImGui::CalcTextSize(paused).x + em * 1.7f;
		const float avail = ImGui::GetWindowContentRegionMax().x - ImGui::GetWindowContentRegionMin().x;
		const float name_max = avail - chip_w - rw - em * 1.6f;
		const bool wrap_name = ImGui::CalcTextSize(name).x * 1.2f > name_max && name_max > em * 8;
		const float head_y = ImGui::GetCursorPosY();
		{	/* v110: old text title in the header again, no logo image
		 * (Nelliel request); same heading style as pre-v109. */
			if (wrap_name) ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + name_max);
			ui::heading(name, em * 1.2f);
			if (wrap_name) ImGui::PopTextWrapPos();
		}
		ImGui::SameLine(0, em * 0.7f); ImGui::SetCursorPosY(head_y + em * 0.22f); ui::chip(paused, ui::plate_red_hi);
		ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - rw); ImGui::SetCursorPosY(head_y);
		if (ui::primary_button(resume, ImVec2(rw, em * 1.72f))) overlay_close();
	}
	{	char line[192]; version_line(line, sizeof line);   /* (U4: right-aligned under the header row) */
		if (*line) { float lw = ImGui::CalcTextSize(line).x, avail = ImGui::GetWindowContentRegionMax().x - ImGui::GetWindowContentRegionMin().x;
			if (lw <= avail) { ImGui::SetCursorPosX(ImMax(0.0f, ImGui::GetWindowContentRegionMax().x - lw)); ImGui::TextDisabled("%s", line); }
			else { ImGui::PushTextWrapPos(0.0f); ImGui::TextDisabled("%s", line); ImGui::PopTextWrapPos(); } }   /* v80: wraps, never clips */
	}
	ImGui::Dummy(ImVec2(0, em * 0.2f));
	const float foot = ImGui::GetFrameHeightWithSpacing() + em * 0.9f;
	/* the sections: tabs across the top (UI-03, menu_shell.h); a controller's L1 / R1 (or Ctrl+Tab, Ctrl+Shift+Tab) step them
	 * and the new page's first row takes the focus; left / right on the tabs pick one; D-pad down from the tabs enters
	 * the rows, up from the first row comes back */
	static const int order[TAB_N] = {TAB_DISPLAY, TAB_PERF, TAB_GAME, TAB_CONTROLS, TAB_HELP};   /* v109 mockup order */
	static bool focus_page;
	/* (U12c) Circle goes up one level -- a row: to its tab; the tabs: resumes the game, as Esc does (UI-03) -- unless it had
	 * something to cancel: an edited slider, a combo or the reset dialog in the frame before (ImGui's nav took this
	 * frame's cancel before we look) */
	static bool busy_before;
	ImGuiWindow *menu_win = ImGui::GetCurrentWindow();
	static int open_frames;
	if (ImGui::IsWindowAppearing()) open_frames = 0;
	if (!ImGui::IsAnyItemActive() && !g_modal_open) {   /* (U6) no page step under the reset dialog */
		const bool ctrl = io.KeyCtrl, shift = io.KeyShift; int step = 0;
		if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || (ctrl && shift && ImGui::IsKeyPressed(ImGuiKey_Tab, false))) step = -1;
		if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) || (ctrl && !shift && ImGui::IsKeyPressed(ImGuiKey_Tab, false))) step = 1;
		if (step) { int k = 0; while (k < TAB_N - 1 && order[k] != g_section) k++; g_section = order[(k + step + TAB_N) % TAB_N]; focus_page = true; }
	}
	ImGuiID tab_ids[MENU_TABS_MAX];
	{	const char *labels[TAB_N]; for (int i = 0; i < TAB_N; i++) labels[i] = ui_tr(g_tab_ids[i]);
		menu_tabs(&g_section, order, TAB_N, labels, tab_ids); }
	const ImGuiID tab_now = tab_ids[menu_tab_place(g_section, order, TAB_N)];
	if (open_frames < 2) { ImGui::SetFocusID(tab_now, menu_win); ImGui::SetNavCursorVisible(true); open_frames++; }   /* (the menu opens on the tab in use: ImGui puts the focus on a new window's first item after its first frame) */
	ImGui::Dummy(ImVec2(0, em * 0.15f));
	/* the page: under the tabs, the window's full width (NavFlattened: the D-pad crosses between the tabs and the rows) */
	ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::with_alpha(ui::surface, 0.38f));   /* v111 semi-opaque */
	ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, em * 0.72f);   /* v114: slimmer, still finger-sized */   /* v111: finger-sized, slimmer than v110's slab */
	ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, em * 2.2f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 0.85f, em * 0.55f));
	ImGui::BeginChild("page", ImVec2(0, -foot), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
	                  two_pane ? ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse : 0);   /* two-pane: only the rows/help children scroll (no nested fight, no clipped heading) */
	ImGui::PopStyleVar();   /* WindowPadding (captured by the child) */
	ImGui::PopStyleColor();
	ImGuiWindow *page_win = ImGui::GetCurrentWindow();
	g_menu_page_top = page_win->Pos.y;
	static bool tabs_had_focus;
	ui::tabs_down_enters(tabs_had_focus);   /* (UI-03: down from the tabs: the page's first control) */
	ui::heading(ui_tr(g_tab_ids[g_section]), em * 1.12f);   /* v80: compact heading, rows get the height */
	ImGui::PushStyleColor(ImGuiCol_Text, ui::muted); ImGui::TextWrapped("%s", ui_tr(
#ifdef __ANDROID__
		g_section == TAB_CONTROLS ? "blurb.controls_android" : g_tab_blurb_ids[g_section]
#else
		g_tab_blurb_ids[g_section]
#endif
	)); ImGui::PopStyleColor();
	if (focus_page) { ui::focus_next_item(); focus_page = false; }   /* (the page's first control -- not taken: UI-03) */
	ImGui::Dummy(ImVec2(0, em * 0.2f));
	static void (*const pages[TAB_N])(void) = {page_display, page_performance, page_game, page_controls, page_help};
	static int shown_section = -1;
	static float tab_scroll[TAB_N] = {};   /* v80: each tab remembers its own scroll; first visit = top */
	const bool fb_top = g_fb_want_top && g_section == TAB_GAME;
	if (fb_top) { g_fb_want_top = false; tab_scroll[TAB_GAME] = 0; menu_scroll_cancel(); }
	const bool tab_changed = shown_section != g_section;
	if (tab_changed) { if (shown_section >= 0) tab_scroll[shown_section] = two_pane ? 0 : page_win->Scroll.y; shown_section = g_section; ui::help_label = nullptr; menu_scroll_cancel(); }   /* (U10) a new page: the pane starts at its first row; v80 momentum cancelled */
	/* (U12c, owner: "why so much space for the explanation?") the help pane takes 26 % of the page, 12-16 em
	 * (was a fixed 23 em) -- its texts are a sentence or two; the rows get the rest */
	const float help_w = ImClamp(ImGui::GetContentRegionAvail().x * 0.26f, em * 12, em * 16);
	ImGuiWindow *rows_win = nullptr, *help_win = nullptr;
	if (two_pane) { ImGui::BeginChild("rows-l", ImVec2(-(help_w + em * 0.8f), 0), ImGuiChildFlags_NavFlattened); rows_win = ImGui::GetCurrentWindow(); }
	pages[g_section]();
	if (two_pane) {
		if (tab_changed || fb_top) ImGui::SetScrollY(rows_win, ImClamp(tab_scroll[g_section], 0.0f, rows_win->ScrollMax.y));
		else tab_scroll[g_section] = rows_win->Scroll.y;
		ui::nav_keep_visible();   /* v80: inside the scrolling rows child, where the focus lives */
		ImGui::EndChild();
		ImGui::SameLine(0, em * 0.8f);
		ImGui::BeginChild("help-r", ImVec2(0, 0), ImGuiChildFlags_Borders);
		help_win = ImGui::GetCurrentWindow();
		ui::help_pane();
		ImGui::EndChild();
	}
	if (!two_pane) { if (tab_changed || fb_top) ImGui::SetScrollY(page_win, ImClamp(tab_scroll[g_section], 0.0f, page_win->ScrollMax.y)); else tab_scroll[g_section] = page_win->Scroll.y; }
	ui::nav_keep_visible();   /* (UI-03) */
	ImGui::EndChild();
	ImGui::PopStyleVar(2);
	{	/* v111: soft fade where rows scroll under the page edges, so a
		 * half-scrolled row reads as scrolling, not clipped text */
		ImDrawList *dl = ImGui::GetWindowDrawList();
		const ImVec2 q0 = page_win->Pos, q1(page_win->Pos.x + page_win->Size.x - em * 1.15f, page_win->Pos.y + page_win->Size.y);
		const ImU32 solid = ui::u32(ui::surface, 0.88f), clear = ui::u32(ui::surface, 0.0f);
		if (page_win->Scroll.y > 1.0f)
			dl->AddRectFilledMultiColor(ImVec2(q0.x + 1, q0.y + 1), ImVec2(q1.x, q0.y + em * 0.95f), solid, solid, clear, clear);
		if (page_win->Scroll.y < page_win->ScrollMax.y - 1.0f)
			dl->AddRectFilledMultiColor(ImVec2(q0.x + 1, q1.y - em * 0.95f), ImVec2(q1.x, q1.y - 1), clear, clear, solid, solid);
	}
	{ ImGuiWindow *hits[2] = { two_pane ? rows_win : page_win, help_win }; ImGuiWindow *tgts[2] = { two_pane ? rows_win : page_win, two_pane ? rows_win : help_win }; menu_touch_scroll(hits, tgts, 2); }   /* v80: dragging the help pane scrolls the rows list; header/footer outside both hit rects */
	if (!busy_before && !g_modal_open && g_rebind < 0 && g_pad_rebind < 0 && menu_back(page_win, menu_win, tab_now)) overlay_close();   /* (UI-03) */
	tabs_had_focus = menu_tab_focused(tab_ids, TAB_N);
	/* the foot */
	ImGui::Dummy(ImVec2(0, em * 0.15f));
	const char *quit = quit_label();
	const float qw = ui::plate_width(quit) + em * 1.5f;   /* v114 */   /* v111 plate pad rule */
	const float hint_wrap = ImGui::GetWindowContentRegionMax().x - qw - em * 0.6f;   /* v80 footer guard */
	const float foot_y = ImGui::GetCursorPosY();
#ifdef __ANDROID__
	if (ui::plate_button(ui_tr("foot.capture_android"), ui::PLATE_CAPTURE, ui::accent_ink,
	                     ImVec2(ui::plate_width(ui_tr("foot.capture_android")) + em * 1.5f, em * 1.62f))) g_want_capture = true;   /* v80: no F12 on a phone */
#else
	if (ui::plate_button(ui_tr("foot.capture"), ui::PLATE_CAPTURE, ui::accent_ink,
	                     ImVec2(ui::plate_width(ui_tr("foot.capture")) + em * 0.6f, em * 1.62f))) g_want_capture = true;
#endif
	if (SDL_HasGamepad()) {   /* (UI-01e) the buttons as printed on the pad in use: LB / RB and B on an Xbox pad or the Deck's A/B, Circle on a PlayStation pad */
		int n = 0; SDL_JoystickID *ids = SDL_GetGamepads(&n);
		const int type = ids && n > 0 ? (int)SDL_GetGamepadTypeForID(ids[0]) : -1;
		SDL_free(ids);
		const char *deck = std::getenv("SteamDeck");
		const PadNames *pn = pad_names_of(pad_family(type, deck && !strcmp(deck, "1")));
		const bool keys = GImGui->NavInputSource == ImGuiInputSource_Keyboard;
		char hint[200];
		if (ui::editing()) { if (keys) snprintf(hint, sizeof hint, "%s", ui_tr("foot.edit_key")); else snprintf(hint, sizeof hint, ui_tr("foot.edit_pad"), pn->select, pn->back); }   /* (UI-04) */
		else if (ui::value_focused() && ui::nav_by_pad()) { if (keys) snprintf(hint, sizeof hint, "%s", ui_tr("foot.change_key")); else snprintf(hint, sizeof hint, ui_tr("foot.change_pad"), pn->select, pn->l, pn->r, pn->back); }
		else snprintf(hint, sizeof hint, ui_tr("foot.hint_pad"), pn->l, pn->r, pn->back, pn->menu, pn->menu, pn->view);
		ImGui::SameLine(0, em * 0.8f); ImGui::SetCursorPosY(foot_y + em * 0.32f); ImGui::PushTextWrapPos(hint_wrap); ImGui::TextDisabled("%s", hint); ImGui::PopTextWrapPos();
	} else {   /* (no pad: the keys' words -- on Android, touch's) */
#ifdef __ANDROID__
		const char *h = ui_tr("foot.hint_touch");
#else
		const char *h = ui::editing() ? ui_tr("foot.edit_key") : ui::value_focused() && ui::nav_by_pad() ? ui_tr("foot.change_key") : ui_tr("foot.hint");
#endif
		ImGui::SameLine(0, em * 0.8f); ImGui::SetCursorPosY(foot_y + em * 0.32f); ImGui::PushTextWrapPos(hint_wrap); ImGui::TextDisabled("%s", h); ImGui::PopTextWrapPos();
	}
	if (g_save_failed) {   /* (U8: until a later save succeeds) */
		ImGui::SameLine();
		ImGui::PushStyleColor(ImGuiCol_Text, ui::error);
		ImGui::TextUnformatted(ui_tr("foot.save_failed"));
		ImGui::PopStyleColor();
	}
	ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - qw); ImGui::SetCursorPosY(foot_y);
	if (ui::plate_button(quit, ui::PLATE_QUIT, ImVec4(1.0f, 0.93f, 0.76f, 1), ImVec2(qw, em * 1.62f))) g_want_quit = true;
	busy_before = ImGui::IsAnyItemActive() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) || g_modal_open || g_rebind >= 0 || g_pad_rebind >= 0;
	g_value_edit = ui::editing();
	ImGui::End();
	/* (Senran v12) the Performance page's live preview (and the position edit on any page): the HUD
	 * on the foreground list, over the menu, refreshed this frame -- checkbox/layout/sharpness
	 * changes are visible at once, and the ghost shows while editing even with the master off */
	/* v99: HUD hidden while pause settings/legend are open (it overlapped the
	 * panel/title in Nelliel's T820/T612 screenshots); only the explicit
	 * position-edit mode previews it. HUD settings themselves unchanged and
	 * the normal HUD returns on resume (overlay_marks). */
	if (g_hud_edit) hud_preview_draw();
}

/* ---- the menu bar and everything else the closed state shows (build_closed). All of it runs on the
 * window thread (window.c's present loop), like the full menu. Times are ImGui's own clock (GetTime:
 * io.DeltaTime summed), so the headless path's fixed 1/60 s steps work the same way. */
enum {
	HOT_PX = 4,          /* the top-edge zone: the pointer resting within this many points of the edge opens the bar */
};
static const float HIDE_S = 1.0f, SLIDE_S = 0.16f, PIN_S = 4.0f, TOAST_S = 4.5f, CURSOR_HIDE_S = 3.0f;
static float g_bar_vis;                 /* 0 hidden (parked above the window's top edge) .. 1 fully down */
static bool g_bar_want;                 /* where it's heading */
static double g_hot_since = -1;         /* when the pointer entered the top-edge zone (-1: it isn't there) */
static bool g_hot_block;                /* Escape hid the bar: the pointer must leave the zone before it can re-open it */
static double g_bar_active_t = -1e9;    /* the last moment the pointer was over the bar, a menu was open, or the tab pinned it */
static double g_bar_pin_until = -1e9;   /* the pull tab was tapped: the bar stays at least until then */
static float g_tab_a;                   /* the pull tab's alpha */
static double g_toast_until = -1e9; static bool g_toast_checked;   /* the first-launch menu hint's end (the pull tab shows with it) */
/* the toasts: badges at the top right, newest on top (overlay_toast_titled: posted by any thread, taken in by the next frame) */
struct Toast { char title[48]; char body[224]; double start, until; };
static Toast g_toasts[3]; static int g_ntoasts;
static Toast g_toast_q[8]; static int g_toast_qn;
/* v51: never destroyed. overlay_toast_titled is callable from any guest thread, including
 * during exit teardown after static destructors ran -- Nelliel's v50 log ends with FORTIFY
 * "pthread_mutex_lock called on a destroyed mutex" at exactly this mutex's address. A leaked
 * heap mutex stays lockable for the whole process lifetime. */
static std::mutex &g_toast_mx() { static std::mutex *m = new std::mutex(); return *m; }
static double g_idle_since; static ImVec2 g_last_mouse(-1, -1);
static bool g_dismiss_req;              /* overlay_bar_dismiss (Escape in window.c): close the menus, hide the bar */
static bool g_mouse_captured;           /* io.WantCaptureMouse as of this thread's last ImGui frame (overlay_mouse_captured) */
static const char *g_force_menu; static bool g_force_bar, g_force_toast;   /* RECOMP_OVERLAY_DUMP_UI (overlay_render_forced) */
static bool g_touch_cursor;             /* overlay_touch_cursor: the pointer is a touch mark this frame -- no arrow */
static bool g_skip_draw;                /* overlay_render_forced's warm-up frames: built (ImGui sizes its windows) but not drawn */
static float g_bar_h;                   /* the bar's height this frame, in points (0: none drawn) -- the HUD moves down by it */

void overlay_bar_dismiss(void) { if (!g_ctx) return; if (g_intro) intro_end(); else g_dismiss_req = true; }   /* (Escape: the touch card skipped, else the bar away) */
int overlay_mouse_captured(void) { return g_ctx && g_has_window && g_mouse_captured; }

static void menu_game(void) {
	if (ImGui::MenuItem(g_paused ? ui_tr("header.resume") : ui_tr("header.pause"))) overlay_set_paused(!g_paused);
	ImGui::TextUnformatted("%s", ui_tr("game.volume")); ImGui::SameLine(); volume_slider();
	if (ImGui::MenuItem(ui_tr("bar.capture"),
#ifdef __ANDROID__
		nullptr
#else
		"F12"
#endif
	)) g_want_capture = true;
	if (ImGui::MenuItem(ui_tr("bar.full_menu"),
#ifdef __ANDROID__
		nullptr
#else
		"F10"
#endif
	)) overlay_open();
	ImGui::Separator();
	if (ImGui::MenuItem(quit_label())) g_want_quit = true;
}
static void menu_view(void) {
	if (ImGui::BeginMenu(ui_tr("display.resolution"))) {
		int rs = gfx_gpu_render_scale_wanted();
		for (int i = 0; i < 7; i++) { char l[48]; scale_label(l, sizeof l, g_scale_steps[i]); if (ImGui::MenuItem(l, nullptr, rs == g_scale_steps[i])) gfx_gpu_render_scale_request(g_scale_steps[i]); }
		ImGui::Separator();
		int mw = scale_for_window();
		if (mw) { char l[48]; std::snprintf(l, sizeof l, ui_tr("bar.match_window"), mw / 2); if (ImGui::MenuItem(l)) gfx_gpu_render_scale_request(mw); }
		if (ImGui::MenuItem(ui_tr("bar.cycle"),
#ifdef __ANDROID__
			nullptr
#else
			"F2"
#endif
		)) gfx_gpu_render_scale_cycle();
		ImGui::EndMenu();
	}
	if (ImGui::BeginMenu(ui_tr("display.fit"))) {
		int am = window_get_aspect();
		for (int i = 0; i < 3; i++) if (ImGui::MenuItem(ui_tr(g_aspect_names[i]), nullptr, am == i)) window_set_aspect(i);
		ImGui::EndMenu();
	}
#ifndef __ANDROID__
	bool fs = window_get_fullscreen() != 0;
	if (ImGui::MenuItem(ui_tr("display.fullscreen"), nullptr, &fs)) window_set_fullscreen(fs ? 1 : 0);
#endif
	ImGui::Separator();
	prefs_load();
	if (game_option("fov")) { ImGui::TextDisabled("%s", ui_tr("game.fov")); ImGui::SetNextItemWidth(170 * g_ui_scale); if (ui::slider_float("##fov", &P.fov, 0.75f, 1.5f, "%.2fx")) set_fov(P.fov); }
	if (game_option("view_distance")) { ImGui::TextDisabled("%s", ui_tr("game.view")); ImGui::SetNextItemWidth(170 * g_ui_scale); if (ui::slider_float("##view", &P.view, 1.0f, 3.0f, "%.2fx")) set_view(P.view); }
	if (game_option("scenery_detail")) { ImGui::TextDisabled("%s", ui_tr("game.scen")); ImGui::SetNextItemWidth(170 * g_ui_scale); if (ui::slider_float("##scen", &P.scen, 1.0f, 8.0f, "%.1fx")) set_scen(P.scen); }
	if (game_option("character_detail")) { ImGui::TextDisabled("%s", ui_tr("game.chr")); ImGui::SetNextItemWidth(170 * g_ui_scale); if (ui::slider_float("##chr", &P.chr, 1.0f, 8.0f, "%.1fx")) set_chr(P.chr); }
	if (ImGui::BeginMenu(ui_tr("game.fps"))) {
		int l[4], n = fr_list(display_frame_rates_allowed(), l), cur = fr_effective(P.fr, display_frame_rates_allowed());
		const int fast = display_frame_rates_fast();
		for (int i = 0; i < n; i++) {
			char fl[48]; if (fr_is_fast(l[i], fast)) std::snprintf(fl, sizeof fl, ui_tr("bar.fps_fast"), l[i]);   /* (RECOMP_FRAME_RATES_FAST: the game runs faster there) */
			if (ImGui::MenuItem(fr_is_fast(l[i], fast) ? fl : l[i] >= 120 ? ui_tr("bar.fps120") : l[i] >= 60 ? ui_tr("bar.fps60") : l[i] >= 45 ? "Native 45" : "30", nullptr, cur == l[i])) set_frame_rate(l[i]);
		}
		ImGui::EndMenu();
	}
	/* (Senran v12) the bar's HUD entry is the same master toggle as the Performance page
	 * (the old Off/FPS/All picks desynced it); F1 toggles the same thing */
	if (ImGui::BeginMenu(ui_tr("perf.hud_display"))) {
		bool on = hud_display_on();
		if (ImGui::MenuItem(ui_tr("common.on"), nullptr, on)) set_hud_display(true);
		if (ImGui::MenuItem(ui_tr("common.off"),
#ifdef __ANDROID__
			nullptr
#else
			"F1"
#endif
			, !on)) set_hud_display(false);
		ImGui::EndMenu();
	}
}
static void menu_controls(void) {
	prefs_load();
#ifdef __ANDROID__
	/* (v12) the bar's Controls leads with the touch buttons: mode and opacity here, the rest on the page */
	if (ImGui::BeginMenu(ui_tr("ctrl.osb"))) {
		char cur[8]; settings_str("osb", "auto", cur, sizeof cur);
		const struct { const char *id, *v; } modes[3] = {{"ctrl.osb_auto", "auto"}, {"ctrl.osb_on", "on"}, {"ctrl.osb_off", "off"}};
		for (const auto &m : modes) if (ImGui::MenuItem(ui_tr(m.id), nullptr, !strcmp(cur, m.v))) { settings_set_str("osb", m.v); save_settings(); }
		ImGui::EndMenu();
	}
	ImGui::TextDisabled("%s", ui_tr("ctrl.osb_alpha"));
	{ char av[32]; float pct = osb_alpha_parse(settings_str("osb_alpha", "0.5", av, sizeof av)) * 100.0f;   /* read back each frame: the page may have changed it */
	  ImGui::SetNextItemWidth(170 * g_ui_scale);
	  if (ui::slider_float("##osba", &pct, 5.0f, 100.0f, "%.0f%%")) { settings_set_float("osb_alpha", pct / 100.0f); save_settings(); } }
	ImGui::Separator();
#endif
	ImGui::TextDisabled("%s", ui_tr("bar.touch_speed"));
	ImGui::SetNextItemWidth(170 * g_ui_scale);
	if (ui::slider_float("##tcs", &P.tcs, 0.25f, 3.0f, "%.2fx")) set_tcs(P.tcs);
	ImGui::Separator();
	bool gy = P.gyro != 0;
	if (ImGui::MenuItem(ui_tr("bar.gyro_toggle"), nullptr, &gy)) set_gyro(gy);
	if (ImGui::BeginMenu(ui_tr("bar.gyro_pose"))) {
		if (ImGui::MenuItem(ui_tr("bar.upright"), nullptr, !P.gyro_flat)) set_gyro_pose(0);
		if (ImGui::MenuItem(ui_tr("bar.flat"), nullptr, P.gyro_flat != 0)) set_gyro_pose(1);
		ImGui::EndMenu();
	}
	ImGui::TextDisabled("%s", ui_tr("ctrl.gyro_sens"));
	ImGui::SetNextItemWidth(170 * g_ui_scale);
	if (ui::slider_float("##gs", &P.gyro_sens, 0.25f, 3.0f, "%.2fx")) set_gyro_sens(P.gyro_sens);
	if (ImGui::MenuItem(ui_tr("ctrl.recentre_btn"), "R3")) motion_recenter();
	ImGui::Separator();
	if (ImGui::MenuItem(ui_tr("bar.controls_ref"))) open_page(TAB_CONTROLS);   /* (the full menu: pauses) */
}
static void menu_help(void) {
#ifndef __ANDROID__
	if (ImGui::MenuItem(ui_tr("bar.shortcuts"))) open_page(TAB_HELP);
#endif
	if (ImGui::MenuItem(ui_tr("bar.about"))) open_page(TAB_HELP);
}
/* the bar: a window the width of the display, exactly one menu-bar high, parked above the top edge by
 * (1 - vis) of its height -- the slide. Its menus are ImGui popups below it. */
static void build_bar(float w) {
	const float h = ImGui::GetFrameHeight();
	g_bar_h = h;
	const float e = g_bar_vis * g_bar_vis * (3.0f - 2.0f * g_bar_vis);   /* smoothstep: eases in and out */
	ImGui::SetNextWindowPos(ImVec2(0, -(1.0f - e) * (h + 1)));
	ImGui::SetNextWindowSize(ImVec2(w, h));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
	const ImVec4 bg = ui::with_alpha(ui::surface, 0.96f);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, bg);
	ImGui::PushStyleColor(ImGuiCol_MenuBarBg, bg);
	const ImGuiWindowFlags fl = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
		ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing;
	const bool open = ImGui::Begin("##menubar", nullptr, fl);
	ImGui::PopStyleVar(4);   /* (the bar window's own: the menus it opens get the theme's padding, a little tighter) */
	if (open && ImGui::BeginMenuBar()) {
		const float em = ImGui::GetFontSize();
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 0.7f, em * 0.55f));
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(em * 0.6f, em * 0.45f));
		/* (headless dump: a menu forced open -- OpenPopup here shares BeginMenu's ID scope, so the ids match) */
		if (g_force_menu) {   /* (U12b) the dump's selector key -> the translated menu label, in this frame's language */
			const char *k = g_force_menu; g_force_menu = nullptr;
			if (!strcmp(k, "Game")) ImGui::OpenPopup(ui_tr("nav.game"));
			else if (!strcmp(k, "View")) ImGui::OpenPopup(ui_tr("bar.view"));
			else if (!strcmp(k, "Controls")) ImGui::OpenPopup(ui_tr("nav.controls"));
			else if (!strcmp(k, "Help")) ImGui::OpenPopup(ui_tr("nav.help"));
			else ImGui::OpenPopup(k);
		}
		if (ImGui::BeginMenu(ui_tr("nav.game"))) { menu_game(); ImGui::EndMenu(); }
		if (ImGui::BeginMenu(ui_tr("bar.view"))) { menu_view(); ImGui::EndMenu(); }
		if (ImGui::BeginMenu(ui_tr("nav.controls"))) { menu_controls(); ImGui::EndMenu(); }
		if (ImGui::BeginMenu(ui_tr("nav.help"))) { menu_help(); ImGui::EndMenu(); }
		ImGui::PopStyleVar(2);
		ImGui::EndMenuBar();
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
}
/* the pull tab: a small rounded tongue at the top centre with a chevron, in a window of its own size so
 * it's hoverable and tappable (touch has no top-edge hover); a tap brings the bar down and pins it a while */
static void build_tab(float w, double t) {
	const float tw = 72, th = 14;
	ImGui::SetNextWindowPos(ImVec2(w * 0.5f - tw * 0.5f, 0));
	ImGui::SetNextWindowSize(ImVec2(tw, th));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	const ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
		ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("##pulltab", nullptr, fl)) {
		if (ImGui::InvisibleButton("tab", ImVec2(tw, th))) { g_bar_want = true; g_bar_pin_until = t + PIN_S; g_bar_active_t = t; }
		const bool hov = ImGui::IsItemHovered();
		/* the window is the hit area; the picture goes on the foreground list, over anything else (the HUD
		 * panel sits at the top-left on the background list). NB ImGui 1.92.8+ takes AddRect(..., rounding,
		 * THICKNESS, flags): flags passed in the thickness slot draw a 192-px-thick outline (a star burst). */
		ImDrawList *dl = ImGui::GetForegroundDrawList();
		const ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
		dl->AddRectFilled(p0, p1, IM_COL32(30, 30, 36, (int)(g_tab_a * (hov ? 240 : 190))), 6.0f, ImDrawFlags_RoundCornersBottom);
		dl->AddRect(p0, p1, IM_COL32(255, 255, 255, (int)(g_tab_a * 60)), 6.0f, 1.0f, ImDrawFlags_RoundCornersBottom);
		const ImU32 c = IM_COL32(230, 230, 240, (int)(g_tab_a * 235));
		const float cx = (p0.x + p1.x) * 0.5f, cy = p0.y + th * 0.3f;
		dl->AddLine(ImVec2(cx - 6, cy), ImVec2(cx, cy + 5), c, 2.0f);
		dl->AddLine(ImVec2(cx, cy + 5), ImVec2(cx + 6, cy), c, 2.0f);
	}
	ImGui::End();
	ImGui::PopStyleVar(3);
}
extern "C" void overlay_touch_cursor(int on) { g_touch_cursor = on != 0; }
extern "C" void overlay_toast_titled(const char *title, const char *body, double seconds) {
	std::lock_guard<std::mutex> l(g_toast_mx());
	if (g_toast_qn == 8) { std::memmove(g_toast_q, g_toast_q + 1, sizeof g_toast_q[0] * 7); g_toast_qn--; }   /* (a burst: the oldest unseen goes) */
	Toast &q = g_toast_q[g_toast_qn++];
	std::snprintf(q.title, sizeof q.title, "%s", title ? title : ""); std::snprintf(q.body, sizeof q.body, "%s", body ? body : "");
	q.start = 0; q.until = seconds;   /* (a duration until taken in) */
}
extern "C" void overlay_toast(const char *msg, double seconds) { overlay_toast_titled(nullptr, msg, seconds); }
/* the posted toasts into the stack: one already showing (same title and text) runs on instead of stacking twice;
 * three at most, the oldest dropped; each gone when its time is up */
static void toasts_take(double t) {
	{
		std::lock_guard<std::mutex> l(g_toast_mx());
		for (int i = 0; i < g_toast_qn; i++) {
			Toast q = g_toast_q[i]; double dur = q.until;
			int k = 0; while (k < g_ntoasts && (std::strcmp(g_toasts[k].title, q.title) || std::strcmp(g_toasts[k].body, q.body))) k++;
			if (k < g_ntoasts) { g_toasts[k].until = t + dur; continue; }
			if (g_ntoasts == 3) g_ntoasts--;
			std::memmove(g_toasts + 1, g_toasts, sizeof g_toasts[0] * g_ntoasts); g_ntoasts++;
			q.start = t; q.until = t + dur; g_toasts[0] = q;
		}
		g_toast_qn = 0;
	}
	int n = 0; for (int i = 0; i < g_ntoasts; i++) if (t < g_toasts[i].until) g_toasts[n++] = g_toasts[i];
	g_ntoasts = n;
}
/* A toast as a badge at the top right (below the menu bar when it's down): a dark card with an amber edge, the
 * title in amber, the text under it, wrapped to a third of the window; "[F10]" in the text draws as a key cap.
 * It slides in, and fades over its last 0.4 s. */
struct ToastTok { const char *s; int n; bool key, brk; float w; };
static int toast_tokens(const char *body, ImFont *font, float fs, float cap_pad, ToastTok *out, int max) {
	int n = 0;
	for (const char *p = body; *p && n < max; ) {
		if (*p == '\n') { out[n++] = {p, 0, false, true, 0}; p++; continue; }
		if (*p == ' ') { p++; continue; }
		const char *e = p; bool key = *p == '[' && std::strchr(p, ']');
		if (key) { e = std::strchr(p, ']') + 1; out[n] = {p + 1, (int)(e - p - 2), true, false, 0}; }
		else { while (*e && *e != ' ' && *e != '\n' && !(*e == '[' && e > p)) e++; out[n] = {p, (int)(e - p), false, false, 0}; }
		out[n].w = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, out[n].s, out[n].s + out[n].n).x + (key ? 2 * cap_pad : 0);
		n++; p = e;
	}
	return n;
}
static void build_toasts(float w, float hgt, double t) {
	(void)hgt;
	/* (GetFontSize carries the window's scale, ui_scale.h: a toast keeps the share of the window it has at 1280x720) */
	ImFont *font = ImGui::GetFont(); const float fs = ImGui::GetFontSize();   /* v39: small toast, must not cover the game (was 2x on wide windows) */
	const float pad = fs * 0.5f, edge = fs * 0.22f, cap_pad = fs * 0.25f, space = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, " ").x, lh = fs * 1.35f;
	const float maxw = fminf(w * 0.24f, fs * 22.0f);
	float y = fs * 0.75f + g_bar_h * g_bar_vis;
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	for (int i = 0; i < g_ntoasts; i++) {
		const Toast &q = g_toasts[i];
		const float in = g_has_window ? (float)fmin(1.0, (t - q.start) / 0.15) : 1.0f, a = (float)fmin(1.0, (q.until - t) / 0.4) * in;   /* (a headless dump: as it settles) */
		ToastTok tok[64]; const int nt = toast_tokens(q.body, font, fs, cap_pad, tok, 64);
		/* the lines: tokens laid left to right, a new line at a "\n" or where the next would pass maxw */
		float lx = 0, widest = q.title[0] ? font->CalcTextSizeA(fs, FLT_MAX, 0.0f, q.title).x : 0; int lines = nt ? 1 : 0;
		float tx[64], ty_line[64];
		for (int k = 0; k < nt; k++) {
			if (tok[k].brk) { lines++; lx = 0; tx[k] = 0; ty_line[k] = (float)(lines - 1); continue; }
			if (lx > 0 && lx + space + tok[k].w > maxw) { lines++; lx = 0; }
			if (lx > 0) lx += space;
			tx[k] = lx; ty_line[k] = (float)(lines - 1); lx += tok[k].w; if (lx > widest) widest = lx;
		}
		const float cw = widest + 2 * pad + edge, ch = (q.title[0] ? lh : 0) + lines * lh + 2 * pad - (lh - fs);
		const float x0 = w - fs * 0.75f - cw + (1 - in) * fs * 1.5f;
		const ImVec2 p0(x0, y), p1(x0 + cw, y + ch);
		dl->AddRectFilled(p0, p1, IM_COL32(18, 20, 26, (int)(a * 205)), fs * 0.4f);
		dl->AddRectFilled(p0, ImVec2(p0.x + edge, p1.y), IM_COL32(255, 186, 72, (int)(a * 255)), fs * 0.4f, ImDrawFlags_RoundCornersLeft);
		dl->AddRect(p0, p1, IM_COL32(255, 255, 255, (int)(a * 40)), fs * 0.4f);
		float cy = y + pad, cx = x0 + edge + pad;
		if (q.title[0]) { dl->AddText(font, fs, ImVec2(cx, cy), IM_COL32(255, 196, 92, (int)(a * 255)), q.title); cy += lh; }
		for (int k = 0; k < nt; k++) {
			if (tok[k].brk) continue;
			const ImVec2 at(cx + tx[k], cy + ty_line[k] * lh);
			if (tok[k].key) {   /* a key cap */
				dl->AddRectFilled(ImVec2(at.x, at.y - fs * 0.12f), ImVec2(at.x + tok[k].w, at.y + fs * 1.12f), IM_COL32(58, 62, 74, (int)(a * 255)), fs * 0.2f);
				dl->AddRect(ImVec2(at.x, at.y - fs * 0.12f), ImVec2(at.x + tok[k].w, at.y + fs * 1.12f), IM_COL32(150, 156, 172, (int)(a * 255)), fs * 0.2f);
				dl->AddText(font, fs, ImVec2(at.x + cap_pad, at.y), IM_COL32(255, 255, 255, (int)(a * 255)), tok[k].s, tok[k].s + tok[k].n);
			} else dl->AddText(font, fs, at, IM_COL32(232, 234, 240, (int)(a * 255)), tok[k].s, tok[k].s + tok[k].n);
		}
		y = p1.y + fs * 0.5f;
	}
}
/* Game > Pause (not the menu): the picture stays, with this over it */
static void build_pause_banner(float w, float hgt) {
	ImFont *font = ImGui::GetFont(); const float fs = ImGui::GetFontSize() * 2.0f;
	const char *const l1 = ui_tr("bar.paused"), *const l2 = ui_tr(
#ifdef __ANDROID__
		"bar.paused_hint_android"
#else
		"bar.paused_hint"
#endif
	);
	const ImVec2 s1 = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, l1), s2 = font->CalcTextSizeA(fs * 0.5f, FLT_MAX, 0.0f, l2);
	const float pad = 12, bw = fmaxf(s1.x, s2.x) + 2 * pad, bh = s1.y + s2.y + 3 * pad;
	const ImVec2 p0(w * 0.5f - bw * 0.5f, hgt * 0.5f - bh * 0.5f), p1(p0.x + bw, p0.y + bh);
	ImDrawList *dl = ImGui::GetBackgroundDrawList();   /* (under the bar's menus, like the HUD) */
	dl->AddRectFilled(p0, p1, IM_COL32(0, 0, 0, 170), 8.0f);
	dl->AddText(font, fs, ImVec2(w * 0.5f - s1.x * 0.5f, p0.y + pad), IM_COL32(255, 255, 255, 255), l1);
	dl->AddText(font, fs * 0.5f, ImVec2(w * 0.5f - s2.x * 0.5f, p0.y + 2 * pad + s1.y), IM_COL32(205, 205, 215, 255), l2);
}
/* v181 cover opak boot Free Battle: panel sudah dipilih di
 * launcher, Mulai langsung boot di belakang cover ini sejak
 * frame pertama -- logo/movie/title/load/Dojo tidak terlihat,
 * input asli di-shield (display.c). Status saja; tombol
 * Lanjut manual hanya bila timeout/tanpa save/dialog
 * bukan-load/apply gagal. Guest tidak dipause. */
static void build_fb_cover(float w, float hgt) {
	if (!fb_cover_visible()) return;
	const float em = ImGui::GetFontSize();
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, hgt),
	                  IM_COL32(24, 20, 19, 255));
	dl->AddRectFilled(ImVec2(0, hgt * 0.5f - em * 3.2f),
	                  ImVec2(w, hgt * 0.5f + em * 3.2f),
	                  IM_COL32(46, 40, 37, 255));
	dl->AddLine(ImVec2(0, hgt * 0.5f - em * 3.2f),
	            ImVec2(w, hgt * 0.5f - em * 3.2f),
	            IM_COL32(232, 197, 106, 255), 2.0f);
	dl->AddLine(ImVec2(0, hgt * 0.5f + em * 3.2f),
	            ImVec2(w, hgt * 0.5f + em * 3.2f),
	            IM_COL32(232, 197, 106, 255), 2.0f);
	ImFont *font = ImGui::GetFont();
	const char *title = "FREE BATTLE";
	const float tfs = em * 2.0f;
	const ImVec2 ts = font->CalcTextSizeA(tfs, FLT_MAX, 0.0f, title);
	dl->AddText(font, tfs, ImVec2(w * 0.5f - ts.x * 0.5f,
	            hgt * 0.5f - em * 2.6f), IM_COL32(232, 197, 106, 255),
	            title);
	const int player = settings_int("freebattle_player", 1);
	const int enemy = settings_int("freebattle_enemy", 15);
	const int stage = settings_int("freebattle_stage", 12);
	char line[256];
	if (fb_char_ok(player) && fb_char_ok(enemy))
		snprintf(line, sizeof line, "%s vs %s  ·  %s",
		         fb_char_names[player], fb_char_names[enemy],
		         fb_stage_name(stage));
	else
		snprintf(line, sizeof line, "%s", "Free Battle");
	const ImVec2 ls = font->CalcTextSizeA(em * 1.1f, FLT_MAX, 0.0f, line);
	dl->AddText(font, em * 1.1f, ImVec2(w * 0.5f - ls.x * 0.5f,
	            hgt * 0.5f - em * 0.2f), IM_COL32(245, 242, 235, 255),
	            line);
	const int cover = fb_cover_state();
	const int save_slot = fb_selected_save_slot();
	char status_buf[160];
	const char *status;
	if (cover == FB_COVER_STARTING) status = "Masuk battle...";
	else if (cover == FB_COVER_MANUAL_NEEDED) {
		switch (fb_cover_reason()) {
		case FB_MANUAL_NO_SAVE:
			status = "Tidak ada save yang bisa dimuat otomatis."; break;
		case FB_MANUAL_SLOT_MISSING:
			snprintf(status_buf, sizeof status_buf,
			         "Slot save %d pilihan tidak ada di daftar game.",
			         save_slot);
			status = status_buf; break;
		case FB_MANUAL_NONLOAD_DIALOG:
			status = "Dialog game perlu dijawab manual."; break;
		case FB_MANUAL_APPLY_FAILED:
			status = "Free Battle gagal disiapkan otomatis."; break;
		default:
			status = "Memuat save belum selesai (timeout)."; break;
		}
	} else if (save_slot >= 0) {
		snprintf(status_buf, sizeof status_buf,
		         "Memuat save slot %d...", save_slot);
		status = status_buf;
	} else status = "Memuat save...";
	const ImVec2 ss = font->CalcTextSizeA(em, FLT_MAX, 0.0f, status);
	dl->AddText(font, em, ImVec2(w * 0.5f - ss.x * 0.5f,
	            hgt * 0.5f + em * 1.1f), IM_COL32(205, 205, 215, 255),
	            status);
	if (cover == FB_COVER_MANUAL_NEEDED) {
		const float bw = em * 14.0f;
		ImGui::SetNextWindowPos(ImVec2(w * 0.5f, hgt * 0.5f + em * 2.4f),
		                        ImGuiCond_Always, ImVec2(0.5f, 0.5f));
		ImGui::SetNextWindowSize(ImVec2(bw, 0), ImGuiCond_Always);
		ImGui::Begin("##fb-cover-manual", nullptr,
		             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
		             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
		             ImGuiWindowFlags_NoSavedSettings |
		             ImGuiWindowFlags_NoBackground);
		if (ImGui::Button("Lanjut manual##fb_cover_manual",
		                  ImVec2(ImGui::GetContentRegionAvail().x,
		                         em * 2.2f))) {
			if (fb_cover_reveal_manual())
				fprintf(stderr,
				        "freebattle cover: Lanjut manual ditekan reason=%d generation=%d, game terlihat, start tertunda tetap sampai Dojo\\n",
				        fb_cover_reason(),
				        fb_shortcut_generation());
		}
		ImGui::End();
	}
}
/* the HUD while the menu is closed: the touch markers (window.c's gamepad touch) and the performance overlay
 * (metrics.c's F1 lines) -- no window, no input, the foreground draw list only */
static const OverlayMark *g_marks; static int g_nmarks;
static float g_rear[4];   /* the rear panel's rows on the picture, in window points (x, y, w, h); w 0: none */
static char g_osd[6][40]; static int g_nosd;   /* the overlay's lines this frame (metrics_osd_lines) */
static float g_ft[240]; static int g_nft;      /* the full level's frame-time graph this frame (metrics_frame_times); 0: none */
static MetricsSnapshot g_snap; static bool g_full;   /* the full level's numbers this frame (metrics_snapshot) */
int overlay_draws_hud(void) { return g_ctx && g_has_window; }
/* ---- the full performance overlay (F1's level 2): the machine, the game's frames, the renderer and the picture, in
 * coloured groups and three columns. A number this machine or backend does not give is drawn as "-". Sized from the
 * window's height (a vector font: any size is sharp). */
static void perf_fmt(char *b, size_t n, float v, const char *fmt) { if (v < 0) std::snprintf(b, n, "-"); else std::snprintf(b, n, fmt, v); }

/* ---- Senran v3/v12: GameHub-style performance HUD (OSD level 2; the Performance page's
 * HUD Display master + hud_* checkboxes/layout/position, overlay.cpp's hud_* helpers above).
 * Compact translucent panel, no input while playing. Values are real or "-": CPU is the game
 * process's share of all cores (metrics sampler, CLOCK_PROCESS_CPUTIME_ID -- Senran v14: the
 * /proc/stat system total Android restricts read "-"), RAM from /proc/meminfo, TMP/PWR from
 * power_supply sysfs, GPU % from the fence stats' busy ms over the base frame interval (the
 * busy ms small beside it) when they run, else GPU % from devfreq/mali sysfs, else "-" --
 * never renderer time dressed as GPU.
 * Senran v14 light HUD: text/layout/graph rebuild at 2 Hz (the panel still draws every
 * present -- the swapchain buffer is new), sensors sample only for rows shown (RAM/GPU 2 Hz,
 * TMP/PWR 1 Hz, discovery paths cached), fence marks run only while the GPU row shows, and
 * nothing here forces an extra present. */
#include <dirent.h>
#include <ctime>
#include <time.h>
namespace {
struct HudSys { float ram=-1, tmp=-1, pwr=-1, gpu=-1; };   /* CPU is not sampled here: the metrics snapshot's cpu_game_pct (game process, % of all cores) is the CPU row -- Android restricts /proc/stat, which read "-" (Senran v14) */
bool hud_read(const char *path, char *buf, size_t n) {
    FILE *f = std::fopen(path, "r"); if (!f) return false;
    size_t k = std::fread(buf, 1, n - 1, f); std::fclose(f); buf[k] = 0; return k > 0;
}
double hud_now_s() { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
/* Senran v14 (light HUD): sample only the rows shown, RAM/GPU at 2 Hz and TMP/PWR at 1 Hz, and
 * remember which sysfs paths answered -- the old sampler opened /proc/stat + meminfo + battery +
 * up to 16 thermal zones + current/voltage + GPU paths + a devfreq directory scan every 500 ms on
 * the window thread, most of them failing on this phone. A path that never answered is retried at
 * most every 10 s; a cached path that stops answering drops back to discovery. */
HudSys hud_sample(bool want_ram, bool want_tmp, bool want_pwr, bool want_gpu_sysfs) {
    static HudSys cur; static double last_fast = -1, last_slow = -1;
    const double now = hud_now_s(); char buf[4096];
    if ((want_ram || want_gpu_sysfs) && (last_fast < 0 || now - last_fast >= 0.5)) {
        last_fast = now;
        if (want_ram) {
            cur.ram = -1;
            if (hud_read("/proc/meminfo", buf, sizeof buf)) {
                long tot=-1, avail=-1; char *q;
                if ((q=std::strstr(buf,"MemTotal:"))) tot=std::strtol(q+9,nullptr,10);
                if ((q=std::strstr(buf,"MemAvailable:"))) avail=std::strtol(q+13,nullptr,10);
                if (tot>0 && avail>=0 && avail<=tot) cur.ram = 100.0f*(1.0f-(float)avail/(float)tot);
            }
        }
        if (want_gpu_sysfs) {   /* only the fallback when fence busy gives nothing */
            static char gpu_path[320]; static double gpu_retry_at;
            cur.gpu = -1;
            if (gpu_path[0] && hud_read(gpu_path, buf, sizeof buf)) {
                float g=(float)std::atof(buf); if (g>=0&&g<=100) cur.gpu=g; else gpu_path[0]=0;
            }
            if (cur.gpu<0 && now >= gpu_retry_at) {
                gpu_retry_at = now + 10.0; gpu_path[0]=0;
                const char *fixed[] = {"/sys/kernel/gpu/gpu_busy","/sys/class/misc/mali0/device/utilization",
                                       "/sys/devices/platform/soc/soc:gpu/load", nullptr};
                for (int i=0; fixed[i] && cur.gpu<0; i++)
                    if (hud_read(fixed[i],buf,sizeof buf)) { float g=(float)std::atof(buf);
                        if (g>=0&&g<=100) { cur.gpu=g; std::snprintf(gpu_path,sizeof gpu_path,"%s",fixed[i]); } }
                if (cur.gpu<0) if (DIR *d=opendir("/sys/class/devfreq")) {
                    struct dirent *e; while ((e=readdir(d)) && cur.gpu<0) {
                        if (!std::strstr(e->d_name,"gpu") && !std::strstr(e->d_name,"mali")) continue;
                        char path[320]; std::snprintf(path,sizeof path,"/sys/class/devfreq/%s/load",e->d_name);
                        if (hud_read(path,buf,sizeof buf)) { float g=(float)std::atof(buf);
                            if (g>=0&&g<=100) { cur.gpu=g; std::snprintf(gpu_path,sizeof gpu_path,"%s",path); } }
                    }
                    closedir(d);
                }
            }
        }
    }
    if ((want_tmp || want_pwr) && (last_slow < 0 || now - last_slow >= 1.0)) {
        last_slow = now;
        if (want_tmp) {
            static char tmp_path[96]; static float tmp_div = 10.0f; static double tmp_retry_at;
            cur.tmp = -1;
            if (tmp_path[0] && hud_read(tmp_path, buf, sizeof buf)) {
                float t=(float)std::atof(buf)/tmp_div; if (t>0 && t<95) cur.tmp=t; else tmp_path[0]=0;
            }
            if (cur.tmp<0 && now >= tmp_retry_at) {
                tmp_retry_at = now + 10.0; tmp_path[0]=0;
                if (hud_read("/sys/class/power_supply/battery/temp", buf, sizeof buf)) {
                    float t=(float)std::atof(buf)/10.0f;
                    if (t>0 && t<90) { cur.tmp=t; std::snprintf(tmp_path,sizeof tmp_path,"%s","/sys/class/power_supply/battery/temp"); tmp_div=10.0f; }
                }
                if (cur.tmp<0) for (int i=0;i<16;i++) {
                    char path[96]; std::snprintf(path,sizeof path,"/sys/class/thermal/thermal_zone%d/temp",i);
                    if (!hud_read(path,buf,sizeof buf)) continue;
                    float raw=(float)std::atof(buf), div = raw>1000 ? 1000.0f : 1.0f, t=raw/div;
                    if (t>20 && t<95 && t>cur.tmp) { cur.tmp=t; std::snprintf(tmp_path,sizeof tmp_path,"%s",path); tmp_div=div; }
                }
            }
        }
        if (want_pwr) {
            cur.pwr = -1; char b2[256];
            if (hud_read("/sys/class/power_supply/battery/current_now", buf, sizeof buf) &&
                hud_read("/sys/class/power_supply/battery/voltage_now", b2, sizeof b2)) {
                double w = std::fabs(std::atof(buf)) * std::atof(b2) / 1e12;   /* uA x uV */
                if (w>0.05 && w<40) cur.pwr=(float)w;
            }
        }
    }
    return cur;
}
} /* namespace */
static ImVec2 g_hud_panel_min, g_hud_panel_max; static bool g_hud_panel_valid;   /* the last drawn panel (the edit drag's hit area) */
static float g_hud_preview_min_y;   /* Senran v14: >0 in the menu preview: the panel's top stays at/below this */
/* edit_ghost: the position edit shows a panel even with every stat off (and the master off);
 * otherwise all-off draws nothing -- no empty panel while playing */
/* Senran v50: HUD tanpa background hitam/panel, teks diberi shadow gelap.
 * v54: shadow cukup SATU offset diagonal (sebelumnya 5x AddText per teks).
 * Log v53 vs v52: draws/render CPU sama tetapi frame 61 vs 34 ms di combat
 * (lewat ambang vblank 33 ms -> jatuh ke ~16 fps) dan window mark GPU naik
 * 6,9 -> 8,6 ms; teks HUD digambar ulang tiap present, jadi 6x glyph pass
 * per baris adalah biaya murni. Satu shadow tetap terbaca di scene terang. */
/* Senran v56 BISECT UI: HUD kembali perilaku v48 (panel hitam + teks tanpa
 * shadow) untuk memisahkan delta HUD v49/v50 dari opacity/camera/menu_lang.
 * V55 (state cache dicabut, kernel v48) masih drop: median combat 20,9 fps
 * vs 29,1 v52, render/pass sama. Bila v56 pulih => HUD transparan/shadow
 * penyebabnya; bila tetap drop => opacity/camera/menu_lang. Sementara saja:
 * permintaan Nelliel HUD transparan dikembalikan sesudah penyebab ketemu. */
static void hud_text(ImDrawList *dl, ImFont *font, float size, ImVec2 pos, ImU32 col, const char *text) {
    dl->AddText(font, size, pos, col, text);
}
/* Senran v81: HUD text/graph opacity (hud_opacity, default 1) is separate
 * from the black panel opacity (hud_bg_opacity, default 0.65, panel off by
 * default = v80 transparent). Neither touches the touch buttons. */
static float hud_opacity(void) { float v = (float)settings_float("hud_opacity", 1.0); return v < 0.2f ? 0.2f : v > 1.0f ? 1.0f : v; }
static float hud_bg_opacity(void) { float v = (float)settings_float("hud_bg_opacity", 0.65); return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static ImU32 hud_alpha(ImU32 c, float o) {
    unsigned a = (unsigned)((c >> 24) & 0xff);
    a = (unsigned)(a * o + 0.5f); if (a > 255) a = 255;
    return (c & 0x00ffffffu) | (a << 24);
}
struct HudRow { const char *label; char v[48]; char v2[48]; ImU32 col; float label_w, value_w; };   /* v2: a secondary tail, drawn smaller (the GPU busy ms / CPU basis) */
static void build_hud_gamehub(ImDrawList *dl, bool edit_ghost = false) {
    const MetricsSnapshot &m = g_snap;
    ImFont *font = ImGui::GetFont();
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    /* Senran v14 light HUD: rows/title/layout/graph rebuild at 2 Hz; between rebuilds the cached
     * panel is drawn as-is (the swapchain buffer is new every present, so the draw itself stays).
     * Edit/drag bypasses the cache so the preview tracks the finger. */
    struct Cache { double at; int sig; HudRow rows[6]; int nr; char title[96];
                   bool graph, ghost_only, horizontal; float fs, pad, lh, W, h, gh, scale_w, scale_h;
                   float chip_w[6]; int chip_row[6], chip_rows; float graph_fps[120]; int graph_n; };
    static Cache cache; cache.at = cache.at ? cache.at : -1;
    const bool o_gpu = hud_opt("hud_gpu"), o_cpu = hud_opt("hud_cpu"), o_ram = hud_opt("hud_ram"),
               o_pwr = hud_opt("hud_power"), o_tmp = hud_opt("hud_tmp"), o_fps = hud_opt("hud_fps"),
               o_graph = hud_opt("hud_graph");
    const bool horizontal0 = settings_int("hud_perf_layout", 0) != 0;
    /* Senran v48: hud_scale_w = panel length (horizontal), hud_scale_h = panel
     * width (vertical; also scales the text, so both at 0.5 = half-size HUD).
     * Width below the content minimum is clamped so text never overlaps. */
    float scale_w = (float)settings_float("hud_scale_w", 1.0);
    float scale_h = (float)settings_float("hud_scale_h", 1.0);
    if (!(scale_w >= 0.5f)) scale_w = scale_w > 0 ? 0.5f : 1.0f; if (scale_w > 2.0f) scale_w = 2.0f;
    if (!(scale_h >= 0.5f)) scale_h = scale_h > 0 ? 0.5f : 1.0f; if (scale_h > 2.0f) scale_h = 2.0f;
    const float width_ratio = scale_w / scale_h;
    const int sig = (o_gpu?1:0)|(o_cpu?2:0)|(o_ram?4:0)|(o_pwr?8:0)|(o_tmp?16:0)|(o_fps?32:0)|(o_graph?64:0)
                  | (horizontal0?128:0) | (edit_ghost?256:0) | ((int)disp.x<<9) | ((int)disp.y<<21);
    const double now_s = hud_now_s();
    const bool rebuild = g_hud_edit || cache.sig != sig || cache.scale_w != scale_w || cache.scale_h != scale_h || now_s - cache.at >= 0.5;
    HudRow rows[6] = {}; int nr = 0; char title[96] = {};
    bool graph = o_graph, ghost_only = false, horizontal = horizontal0;
    float fs = (disp.y/42.0f < 13.0f ? 13.0f : disp.y/42.0f > 30.0f ? 30.0f : disp.y/42.0f) * scale_h;
    if (fs < 7.0f) fs = 7.0f;
    float pad = fs*0.55f, lh = fs*1.3f, W = 0, h = 0, gh = 0;
    float chip_w[6] = {}; int chip_row[6] = {}, chip_rows = 0;
    float graph_fps[120]; int graph_n = 0;
    const float v2_scale = 0.78f;   /* the secondary tail's size (the GPU busy ms), both layouts */
    if (!rebuild) {
        nr = cache.nr; graph = cache.graph; ghost_only = cache.ghost_only; horizontal = cache.horizontal;
        fs = cache.fs; pad = cache.pad; lh = cache.lh; W = cache.W; h = cache.h; gh = cache.gh;
        chip_rows = cache.chip_rows; graph_n = cache.graph_n;
        for (int i = 0; i < 6; i++) { rows[i] = cache.rows[i]; chip_w[i] = cache.chip_w[i]; chip_row[i] = cache.chip_row[i]; }
        for (int i = 0; i < graph_n; i++) graph_fps[i] = cache.graph_fps[i];
        std::snprintf(title, sizeof title, "%s", cache.title);
        if (ghost_only && !edit_ghost) { g_hud_panel_valid = false; return; }
    } else {
    const HudSys sys = hud_sample(o_ram, o_tmp, o_pwr, o_gpu && gfx_gpu_fence_busy_ms() < 0);
    auto pct = [&](const char *l, float v, ImU32 c) {
        rows[nr].label=l; rows[nr].col=c;
        if (v>=0) std::snprintf(rows[nr].v,48,"%.0f%%",v); else std::snprintf(rows[nr].v,48,"-"); nr++;
    };
    if (o_gpu) {
        /* Honest utilisation first: fence busy ms (RECOMP_GPU_FENCE_STATS) as a share of the
         * base frame interval, "GPU 45% \xc2\xb7 16.8ms" with the ms small beside it; no fence
         * busy -> sysfs load % -> "-": no render_ms fallback. The denominator is m.fps, the
         * metrics snapshot's game (base) fps -- not the window/output fps -- matching the
         * busy figure's own per-game-frame basis (gfx_gpu.c sums the scene+present+window
         * marks over the game present marks). That already covers frame generation: the
         * window mark is submitted right behind every window submit (window.c), and that
         * command buffer holds the post pass -- post_present_blend for the interpolated
         * present, plain post for the original -- plus the overlay, so scene+post+blend
         * GPU work is inside the busy ms while the interval stays the base frame's.
         * window_framegen_stats' blend ms is CPU record time and is deliberately NOT
         * added: it is not GPU time. No base fps yet (nothing presented): "-" for the
         * share, the measured ms still shown. */
        const double fence_busy = gfx_gpu_fence_busy_ms();
        if (fence_busy>=0) { rows[nr].label="GPU"; rows[nr].col=IM_COL32(140,225,120,255);
               if (m.fps>0) { double share = fence_busy/(1000.0/m.fps)*100.0;
                   if (share<0) share=0; if (share>100) share=100;
                   std::snprintf(rows[nr].v,48,"%.0f%%", share); }
               else std::snprintf(rows[nr].v,48,"-");
               std::snprintf(rows[nr].v2,48," \xc2\xb7 %.1fms", fence_busy); nr++; }
        else pct("GPU", sys.gpu, IM_COL32(140,225,120,255));
    }
    if (o_cpu) {   /* Senran v14: the game process, % of all cores (metrics sampler; Android restricts the system total) */
        rows[nr].label="CPU"; rows[nr].col=IM_COL32(110,175,255,255);
        if (m.cpu_game_pct>=0) std::snprintf(rows[nr].v,48,"%.0f%%",m.cpu_game_pct); else std::snprintf(rows[nr].v,48,"-");
        std::snprintf(rows[nr].v2,48," game"); nr++;
    }
    if (o_ram) pct("RAM", sys.ram, IM_COL32(205,145,235,255));
    if (o_pwr) { rows[nr].label="PWR"; rows[nr].col=IM_COL32(240,200,90,255);
        if (sys.pwr>=0) std::snprintf(rows[nr].v,48,"%.1f W",sys.pwr); else std::snprintf(rows[nr].v,48,"-"); nr++; }
    if (o_tmp) { rows[nr].label="TMP"; rows[nr].col=IM_COL32(255,150,110,255);
        if (sys.tmp>=0) std::snprintf(rows[nr].v,48,"%.0f \xc2\xb0""C",sys.tmp); else std::snprintf(rows[nr].v,48,"-"); nr++; }
    if (o_fps) { rows[nr].label="FPS"; rows[nr].col=IM_COL32(120,230,120,255);
        /* Senran v73: with framegen active the HUD counts the generated frames too:
         * output first, the game's own base rate beside it (frame ms is the base frame's) */
        float fg_base=0, fg_out=0, fg_ms=0; int fg_eff=0;
        window_framegen_stats(&fg_base,&fg_out,&fg_ms,&fg_eff);
        if (fg_eff && m.fps>0 && fg_out > m.fps*1.15f) {   /* v90: submitted output/base, also 90/45 and 120/60 */
            std::snprintf(rows[nr].v,48,"%.0f/%.0f", (double)fg_out, m.fps);
            if (m.frame_ms_avg>0) std::snprintf(rows[nr].v2,48," FG \xc2\xb7 %.1f ms", m.frame_ms_avg);
        } else if (m.native_requested >= 45) {   /* Senran v82/v90: N = unique guest frames; N* = movie fallback at 30 */
            std::snprintf(rows[nr].v,48,"%.0fN%s",m.fps,m.native_fallback==1?"*":"");
            if (m.frame_ms_avg>0) std::snprintf(rows[nr].v2,48," \xc2\xb7 %.1f ms dt %.1f", m.frame_ms_avg, m.native_dt_ms);
        }
        else if (m.frame_ms_avg>0) std::snprintf(rows[nr].v,48,"%.0f \xc2\xb7 %.1f ms",m.fps,m.frame_ms_avg);
        else std::snprintf(rows[nr].v,48,"-");
        nr++; }   /* frame ms rides with FPS */
    ghost_only = nr == 0 && !graph;
    std::snprintf(title,sizeof title,"%s%s%s", m.gpu_backend?"Vulkan":"Software",
                  m.gpu_name[0]?" \xc2\xb7 ":"", m.gpu_name[0]?m.gpu_name:"");
    const float avail_w = disp.x - 16.0f > 80.0f ? disp.x - 16.0f : 80.0f;
    auto value_w = [&](const HudRow &r, float size) {
        float w = font->CalcTextSizeA(size,FLT_MAX,0.0f,r.v).x;
        if (r.v2[0]) w += font->CalcTextSizeA(size*v2_scale,FLT_MAX,0.0f,r.v2).x;
        return w;
    };
    /* horizontal chips: "GPU 45% \xc2\xb7 16.8ms" in a row, wrapping to at most 2 rows (the font
     * shrinks on a narrow screen rather than a third row), graph as a strip underneath */
    float row_w[2] = {};
    if (horizontal && !ghost_only) {
        for (int attempt = 0; attempt < 2; attempt++) {
            pad = fs*0.55f; lh = fs*1.3f;
            float total = 0, widest = 0;
            for (int i=0;i<nr;i++) {
                chip_w[i] = font->CalcTextSizeA(fs,FLT_MAX,0.0f,rows[i].label).x
                          + font->CalcTextSizeA(fs,FLT_MAX,0.0f," ").x + value_w(rows[i],fs) + fs*1.0f;
                total += chip_w[i] + (i ? fs*0.35f : 0); if (chip_w[i] > widest) widest = chip_w[i];
            }
            float inner = (total + fs*0.35f) * 0.5f * width_ratio; if (inner < widest) inner = widest;
            if (inner > avail_w - 2*pad) inner = avail_w - 2*pad;
            chip_rows = nr ? 1 : 0; row_w[0] = row_w[1] = 0;
            for (int i=0;i<nr;i++) {
                int r = chip_rows - 1;
                const float need = (row_w[r] > 0 ? fs*0.35f : 0) + chip_w[i];
                if (row_w[r] > 0 && row_w[r] + need > inner && chip_rows < 2) { chip_rows++; r++; row_w[r] = chip_w[i]; }
                else row_w[r] += need;
                chip_row[i] = r;
            }
            const float widest_row = row_w[0] > row_w[1] ? row_w[0] : row_w[1];
            if (widest_row <= avail_w - 2*pad || attempt == 1) break;
            fs *= (avail_w - 2*pad) / widest_row; if (fs < 8.0f) fs = 8.0f;   /* narrow screen: smaller, still 2 rows */
        }
        pad = fs*0.55f; lh = fs*1.3f; gh = graph ? fs*2.2f : 0;
        W = (row_w[0] > row_w[1] ? row_w[0] : row_w[1]) + 2*pad;
        if (nr == 0) W = fs*20.0f * width_ratio;   /* graph only */
        else if (W * width_ratio > W) W *= width_ratio;   /* wider panel; narrower keeps content width */
        if (W > avail_w) W = avail_w;
        h = pad*2 + chip_rows*(lh + fs*0.35f) + (chip_rows > 1 ? fs*0.35f : 0) + (graph ? pad*0.5f + gh : 0);
    } else {
        gh = graph && !ghost_only ? fs*3.2f : 0;
        /* v81: content-tight width (was a fixed 15.5*fs floor): FPS-only
         * panels are no longer a long strip; title/rows/graph decide W,
         * hud_scale_w/h still widen it via width_ratio below. */
        W = 0;
        const float title_w = font->CalcTextSizeA(fs*0.92f,FLT_MAX,0.0f,title).x + 2*pad;
        if (title_w > W) W = title_w;
        for (int i=0;i<nr;i++) {
            const float rw = font->CalcTextSizeA(fs,FLT_MAX,0.0f,rows[i].label).x + fs*1.5f
                           + value_w(rows[i],fs) + 2*pad;
            if (rw > W) W = rw;
        }
        if (W * width_ratio > W) W *= width_ratio;
        if (W > avail_w) W = avail_w;
        h = pad*2 + lh*(1 + (ghost_only ? 1 : nr)) + (graph && !ghost_only ? pad*0.5f + gh : 0);
    }
    for (int i = 0; i < nr; i++) {   /* widths the draw needs, measured once per rebuild */
        rows[i].label_w = font->CalcTextSizeA(fs,FLT_MAX,0.0f,rows[i].label).x;
        rows[i].value_w = value_w(rows[i], fs);
    }
    if (graph && m.nframes >= 2) {   /* decimated to <= 120 points (was up to 240, rebuilt every present) */
        const int step = m.nframes > 120 ? (m.nframes + 119) / 120 : 1;
        for (int i = 0; i < m.nframes && graph_n < 120; i += step) {
            float f = m.frame_ms[i]>0 ? 1000.0f/m.frame_ms[i] : 60.0f; if (f>60) f=60;
            graph_fps[graph_n++] = f;
        }
    }
    cache.at = now_s; cache.sig = sig; cache.nr = nr; cache.graph = graph; cache.ghost_only = ghost_only;
    cache.horizontal = horizontal; cache.fs = fs; cache.pad = pad; cache.lh = lh; cache.W = W; cache.h = h;
    cache.gh = gh; cache.scale_w = scale_w; cache.scale_h = scale_h; cache.chip_rows = chip_rows; cache.graph_n = graph_n;
    for (int i = 0; i < 6; i++) { cache.rows[i] = rows[i]; cache.chip_w[i] = chip_w[i]; cache.chip_row[i] = chip_row[i]; }
    for (int i = 0; i < graph_n; i++) cache.graph_fps[i] = graph_fps[i];
    std::snprintf(cache.title, sizeof cache.title, "%s", title);
    if (ghost_only && !edit_ghost) { g_hud_panel_valid = false; return; }
    }   /* rebuild */
    /* the saved place: hud_x/hud_y as a share of the panel's travel, clamped on screen;
     * the menu bar pushes the top down while it is down (closed state). Senran v14: in the
     * menu preview the panel also stays below the header/tabs (g_menu_page_top), so it never
     * covers the title or the tab row while settings scroll under it. */
    float top = 8.0f + g_bar_h * g_bar_vis;
    if (g_hud_preview_min_y > top) top = g_hud_preview_min_y;
    const float travel_x = disp.x - W - 16.0f > 0 ? disp.x - W - 16.0f : 0;
    const float travel_y = disp.y - h - top - 8.0f > 0 ? disp.y - h - top - 8.0f : 0;
    const float x0 = 8.0f + hud_pos_x() * travel_x, y0 = top + hud_pos_y() * travel_y;
    g_hud_panel_min = ImVec2(x0, y0); g_hud_panel_max = ImVec2(x0 + W, y0 + h); g_hud_panel_valid = true;
    const float hop = hud_opacity();
    /* v81: optional compact black panel, exactly the content rect above
     * (visible rows/graph + pad, position/layout/item/scale aware, travel
     * already clamped to the fullscreen edges). Off = v80 transparent. */
    if (settings_int("hud_background", 0) != 0)
        dl->AddRectFilled(ImVec2(x0,y0), ImVec2(x0+W,y0+h),
                          IM_COL32(5,7,10,(int)(hud_bg_opacity()*255.0f+0.5f)), fs*0.45f);
    if (g_hud_edit)  /* outline hanya saat edit posisi, bukan background HUD */
        dl->AddRect(ImVec2(x0,y0), ImVec2(x0+W,y0+h), hud_alpha(IM_COL32(240,200,90,255), hop), fs*0.45f, 0, 2.0f);
    const float xl = x0 + pad;
    float y = y0 + pad;
    auto draw_graph = [&](float gx, float gy, float gw, float ght) {
        for (float guide : {30.0f, 60.0f}) {
            float ly = gy + ght - ght*guide/60.0f;
            dl->AddLine(ImVec2(gx,ly), ImVec2(gx+gw,ly), hud_alpha(IM_COL32(255,255,255,45), hop), 1.0f);
        }
        if (graph_n >= 2) {
            ImVec2 pts[120];
            for (int i=0;i<graph_n;i++)
                pts[i] = ImVec2(gx + gw*i/(float)(graph_n-1), gy + ght - ght*graph_fps[i]/60.0f);
            dl->AddPolyline(pts, graph_n, hud_alpha(IM_COL32(90,235,110,255), hop), ImDrawFlags_None, fs*0.09f>1.5f?fs*0.09f:1.5f);   /* v56: tanpa shadow graph */
        }
    };
    if (horizontal && !ghost_only) {
        float cx[2] = {xl, xl};
        for (int i=0;i<nr;i++) {
            const int r = chip_row[i];
            const float cy = y + r*(lh + fs*0.7f);
            hud_text(dl, font, fs, ImVec2(cx[r]+fs*0.5f, cy+fs*0.17f), hud_alpha(rows[i].col, hop), rows[i].label);
            const float vx = cx[r]+fs*0.5f+rows[i].label_w+fs*0.28f;
            hud_text(dl, font, fs, ImVec2(vx, cy+fs*0.17f), hud_alpha(IM_COL32(245,245,245,255), hop), rows[i].v);
            if (rows[i].v2[0])   /* secondary, smaller, baseline-aligned with the value */
                hud_text(dl, font, fs*v2_scale,
                            ImVec2(vx + rows[i].value_w - font->CalcTextSizeA(fs*v2_scale,FLT_MAX,0.0f,rows[i].v2).x,
                                   cy+fs*0.17f+fs*(1.0f-v2_scale)*0.85f),
                            hud_alpha(IM_COL32(200,205,215,255), hop), rows[i].v2);
            cx[r] += chip_w[i] + fs*0.35f;
        }
        y += chip_rows*(lh + fs*0.35f) + (chip_rows > 1 ? fs*0.35f : 0);
        if (graph) { y += pad*0.5f; draw_graph(xl, y, W-2*pad, gh); }
    } else {
        hud_text(dl, font, fs*0.92f, ImVec2(xl,y), hud_alpha(IM_COL32(200,205,215,255), hop), title); y += lh;
        if (ghost_only) {
            hud_text(dl, font, fs, ImVec2(xl,y), hud_alpha(IM_COL32(240,200,90,255), hop), ui_tr("perf.hud_edit_hint"));
        } else {
            /* Senran v49: values left-aligned right beside the label column
             * (was right-aligned at the panel edge, far from the label when
             * hud_scale_w widens the panel; the v48 sliders are unchanged). */
            float label_col = 0;
            for (int i=0;i<nr;i++) if (rows[i].label_w > label_col) label_col = rows[i].label_w;
            const float vx = xl + label_col + fs*0.5f;
            for (int i=0;i<nr;i++) {
                hud_text(dl, font, fs, ImVec2(xl,y), hud_alpha(rows[i].col, hop), rows[i].label);
                hud_text(dl, font, fs, ImVec2(vx,y), hud_alpha(IM_COL32(245,245,245,255), hop), rows[i].v);
                if (rows[i].v2[0])   /* secondary, smaller, baseline-aligned, follows the value */
                    hud_text(dl, font, fs*v2_scale,
                                ImVec2(vx + font->CalcTextSizeA(fs,FLT_MAX,0.0f,rows[i].v).x,
                                       y+fs*(1.0f-v2_scale)*0.85f),
                                hud_alpha(IM_COL32(200,205,215,255), hop), rows[i].v2);
                y += lh;
            }
            if (graph) { y += pad*0.5f; draw_graph(xl, y, W-2*pad, gh); }
        }
    }
}
/* (Senran v12) the menu's live preview + position edit (build_ui: the Performance page, or any
 * page while editing): the snapshot refreshes here (the menu pauses the game, so overlay_marks
 * never runs), the panel draws on the foreground list over the menu whatever the master says,
 * and in edit mode an invisible button over the panel drags it (touch or mouse) while a Done
 * button sits at the top right -- the panel may cover the page's own button */
static void hud_preview_draw(void) {
    gfx_gpu_fence_set_wanted(hud_opt("hud_gpu") ? 1 : 0);   /* the preview's GPU row is live too */
    g_hud_preview_min_y = g_menu_page_top + 8.0f;   /* below the menu header/tabs */
    { static double last_snap = -1; const double now_s = hud_now_s();
      if (last_snap < 0 || now_s - last_snap >= 0.5) { last_snap = now_s; metrics_snapshot(&g_snap); } }
    g_bar_h = 0;   /* no menu bar over the full menu: the preview sits where the HUD will */
    build_hud_gamehub(ImGui::GetForegroundDrawList(), g_hud_edit);
    if (!g_hud_edit) return;
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    if (g_hud_panel_valid) {
        const ImVec2 size(g_hud_panel_max.x - g_hud_panel_min.x, g_hud_panel_max.y - g_hud_panel_min.y);
        ImGui::SetNextWindowPos(g_hud_panel_min);
        ImGui::SetNextWindowSize(size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        const ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoMove;
        if (ImGui::Begin("##hudedit", nullptr, fl)) {
            static bool dragging;
            ImGui::InvisibleButton("drag", size);
            if (ImGui::IsItemActive()) {
                dragging = true;
                const ImVec2 d = ImGui::GetIO().MouseDelta;
                const float tx = disp.x - size.x - 16.0f, ty = disp.y - size.y - 16.0f;
                if ((d.x || d.y) && (tx > 0 || ty > 0)) {
                    if (tx > 0) g_hud_ex = hud_clamp01(g_hud_ex + d.x / tx);
                    if (ty > 0) g_hud_ey = hud_clamp01(g_hud_ey + d.y / ty);
                    g_hud_dirty = true;
                }
            }
            else if (dragging) { dragging = false; hud_edit_save(); }   /* once, when the drag ends */
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }
    const char *done = ui_tr("perf.hud_edit_done");
    const float dw = ImGui::CalcTextSize(done).x + ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetStyle().WindowPadding.x * 2;
    ImGui::SetNextWindowPos(ImVec2(disp.x - dw - 12.0f, 12.0f));
    if (ImGui::Begin("##huddone", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing)) {
        if (ImGui::Button(done)) hud_edit_end();
    }
    ImGui::End();
}

static void build_perf_full(ImDrawList *dl) {
	const MetricsSnapshot &m = g_snap;
	ImFont *font = ImGui::GetFont();
	const float H = ImGui::GetIO().DisplaySize.y, fs = H / 46.0f < 13.0f ? 13.0f : H / 46.0f > 30.0f ? 30.0f : H / 46.0f;
	const float pad = fs * 0.6f, lh = fs * 1.25f, W = fs * 21.0f;
	const float x0 = 8, y0 = 8 + g_bar_h * g_bar_vis;
	const ImU32 c_gpu = IM_COL32(140, 225, 120, 255), c_cpu = IM_COL32(110, 175, 255, 255), c_ram = IM_COL32(205, 145, 235, 255),
	            c_txt = IM_COL32(245, 245, 245, 255), c_mut = IM_COL32(170, 170, 180, 255), c_ren = IM_COL32(240, 200, 90, 255), c_dsp = IM_COL32(150, 195, 245, 255);
	const float cx1 = x0 + pad + fs * 9.0f, cx2 = x0 + pad + fs * 14.5f, cx3 = x0 + W - pad;   /* right edges of the three value columns */
	struct Row { const char *label; ImU32 col; char v[3][48]; };
	auto text_r = [&](float xr, float y, ImU32 col, const char *t) { const float w = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, t).x; hud_text(dl, font, fs, ImVec2(xr - w, y), col, t); };
	auto gb = [](char *b, size_t n, float mb, const char *pre) { if (mb < 0) std::snprintf(b, n, "%s-", pre); else std::snprintf(b, n, "%s%.1f GB", pre, mb / 1024.0f); };
	const bool mach = m.machine != 0;

	Row top[6] = {};
	top[0].label = "GPU"; top[0].col = c_gpu;
	perf_fmt(top[0].v[0], 48, mach ? m.gpu_pct : -1, "%.0f%%"); perf_fmt(top[0].v[1], 48, mach ? m.gpu_temp_c : -1, "%.0f \xc2\xb0""C");
	if (mach && m.gpu_power_w >= 0 && m.gpu_clock_mhz >= 0) std::snprintf(top[0].v[2], 48, "%.0f W  %.0f MHz", m.gpu_power_w, m.gpu_clock_mhz); else perf_fmt(top[0].v[2], 48, mach ? m.gpu_power_w : -1, "%.0f W");
	top[1].label = "VRAM"; top[1].col = c_gpu; gb(top[1].v[0], 48, mach ? m.vram_used_mb : -1, ""); gb(top[1].v[1], 48, mach ? m.vram_total_mb : -1, "/ ");
	top[2].label = "CPU"; top[2].col = c_cpu; perf_fmt(top[2].v[0], 48, mach ? m.cpu_game_pct : -1, "%.0f%%");   /* Senran v14: the game process, % of all cores (Android restricts the system total) */
	if (mach && m.cpu_total_pct >= 0) std::snprintf(top[2].v[1], 48, "sys %.0f%%", m.cpu_total_pct); else std::snprintf(top[2].v[1], 48, "game/all cores");
	std::snprintf(top[2].v[2], 48, "%d thr", m.threads);
	top[3].label = "RAM"; top[3].col = c_ram; gb(top[3].v[0], 48, mach ? m.ram_used_mb : -1, ""); gb(top[3].v[1], 48, mach ? m.ram_total_mb : -1, "/ "); gb(top[3].v[2], 48, mach ? m.ram_game_mb : -1, "game ");
	top[4].label = "FPS"; top[4].col = c_txt; std::snprintf(top[4].v[0], 48, "%.0f", m.fps);
	if (m.low1_fps >= 0) std::snprintf(top[4].v[1], 48, "1%% low %.0f", m.low1_fps); else std::snprintf(top[4].v[1], 48, "1%% low -");
	if (m.low01_fps >= 0) std::snprintf(top[4].v[2], 48, "0.1%% low %.0f", m.low01_fps); else std::snprintf(top[4].v[2], 48, "0.1%% low -");
	top[5].label = "Frame"; top[5].col = c_txt; std::snprintf(top[5].v[0], 48, "%.1f ms", m.frame_ms_avg); std::snprintf(top[5].v[1], 48, "max %.1f ms", m.frame_ms_max);

	/* the renderer's and the picture's rows: a label and one value at the right edge */
	char rv[8][48]; const char *rl[8]; ImU32 rc[8]; int nr = 0;
	auto row2 = [&](const char *l, ImU32 c) -> char * { rl[nr] = l; rc[nr] = c; return rv[nr++]; };
	perf_fmt(row2(ui_tr("sys.render"), c_ren), 48, m.render_ms, "%.2f ms");
	{ const double fb = gfx_gpu_fence_busy_ms();   /* Senran v11: fence-stats busy (SDL's GPU API has no timestamp queries) */
	  if (fb >= 0) std::snprintf(row2(ui_tr("sys.gpu_busy"), c_ren), 48, "%.1f ms/frame", fb);
	  else std::snprintf(row2(ui_tr("sys.gpu_busy"), c_ren), 48, "-"); }
	if (m.builds >= 0) std::snprintf(row2(ui_tr("sys.builds"), c_ren), 48, "%.1f (%.2f ms)", m.builds, m.build_ms); else std::snprintf(row2(ui_tr("sys.builds"), c_ren), 48, "-");
	perf_fmt(row2(ui_tr("sys.waits"), c_ren), 48, m.waits_ms, "%.2f ms");
	perf_fmt(row2(ui_tr("sys.uploads"), c_ren), 48, m.tex_uploads, "%.1f per frame");
	perf_fmt(row2(ui_tr("sys.draws_waiting"), c_ren), 48, m.skipped, "%.1f per frame");
	std::snprintf(row2(ui_tr("sys.scenes"), c_ren), 48, m.fallback ? "%u / %u (%u software)" : "%u / %u", m.scenes, m.draws, m.fallback);
	std::snprintf(row2(ui_tr("sys.audio"), c_ren), 48, m.audio_underruns ? "%u ms, %u underruns" : "%u ms", m.audio_ms, m.audio_underruns);
	char dv[6][64]; const char *dl_[6]; int nd = 0;
	uint32_t ww = 0, wh = 0; window_pixel_size(&ww, &wh);
	const float rs = m.render_scale > 0 ? m.render_scale : 1.0f;
	dl_[nd] = ui_tr("sys.window"); if (ww && wh) std::snprintf(dv[nd++], 64, "%ux%u", ww, wh); else std::snprintf(dv[nd++], 64, "-");
	dl_[nd] = ui_tr("sys.game_image"); std::snprintf(dv[nd++], 64, "%dx%d (%gx)", (int)(960 * rs + 0.5f), (int)(544 * rs + 0.5f), rs);
	dl_[nd] = ui_tr("sys.upscaling"); std::snprintf(dv[nd++], 64, "%s", gfx_gpu_fsr_active() ? "FSR" : "bilinear");
	dl_[nd] = ui_tr("sys.frame_limit");
	if (m.native_requested >= 45) std::snprintf(dv[nd++], 64, m.native_fallback == 1 ? "30 FPS movie fallback (Native %d)" : "%d FPS Native", m.native_fallback == 1 ? m.native_requested : m.native_effective);
	else std::snprintf(dv[nd++], 64, "%d FPS", display_frame_rate());
	dl_[nd] = ui_tr("sys.presentation"); std::snprintf(dv[nd++], 64, "%s", window_present_mode());
	dl_[nd] = ui_tr("sys.renderer"); std::snprintf(dv[nd++], 64, "%s", m.gpu_backend ? "GPU" : "software");

	const char *title = std::getenv("RECOMP_GAME_NAME"); if (!title || !*title) title = std::getenv("RECOMP_TITLE"); if (!title || !*title) title = "Project Nativ";
	const float gh = fs * 2.6f;
	const float h = pad * 2 + lh * (1 + 6) + pad + gh + pad + lh * nr + pad * 0.5f + lh * nd + pad * 0.5f + lh * 2;
	float y = y0 + pad; const float xl = x0 + pad;
	dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + W, y0 + h), IM_COL32(10, 12, 16, 0), fs * 0.45f);   /* v59: HUD transparan murah */
	hud_text(dl, font, fs, ImVec2(xl, y), c_mut, title); y += lh;
	for (const Row &r : top) {
		hud_text(dl, font, fs, ImVec2(xl, y), r.col, r.label);
		if (r.v[0][0]) text_r(cx1, y, c_txt, r.v[0]);
		if (r.v[1][0]) text_r(cx2, y, c_txt, r.v[1]);
		if (r.v[2][0]) text_r(cx3, y, c_txt, r.v[2]);
		y += lh;
	}
	/* the graph: the newest frames, newest at the right; guides at 16.7 ms (60 fps) and 33.3 ms (30 fps); the scale is
	 * 50 ms, or the worst frame shown when that is longer */
	y += pad * 0.5f;
	const float gx = xl, gw = W - 2 * pad, gy = y;
	if (m.nframes >= 2) {
		float top_ms = 50.0f; for (int i = 0; i < m.nframes; i++) if (m.frame_ms[i] > top_ms) top_ms = m.frame_ms[i];
		for (float guide : {1000.0f / 60.0f, 1000.0f / 30.0f}) { const float ly = gy + gh - gh * guide / top_ms; dl->AddLine(ImVec2(gx, ly), ImVec2(gx + gw, ly), IM_COL32(255, 255, 255, 55), 1.0f); }
		ImVec2 pts[METRICS_GRAPH];
		for (int i = 0; i < m.nframes; i++) pts[i] = ImVec2(gx + gw * i / (float)(m.nframes - 1), gy + gh - gh * m.frame_ms[i] / top_ms);
		dl->AddPolyline(pts, m.nframes, IM_COL32(225, 235, 255, 230), ImDrawFlags_None, fs * 0.08f > 1.0f ? fs * 0.08f : 1.0f);   /* v56: tanpa shadow graph */
	}
	y = gy + gh + pad;
	for (int i = 0; i < nr; i++) { hud_text(dl, font, fs, ImVec2(xl, y), rc[i], rl[i]); text_r(cx3, y, c_txt, rv[i]); y += lh; }
	y += pad * 0.5f;
	for (int i = 0; i < nd; i++) { hud_text(dl, font, fs, ImVec2(xl, y), c_dsp, dl_[i]); text_r(cx3, y, c_txt, dv[i]); y += lh; }
	y += pad * 0.5f;
	hud_text(dl, font, fs, ImVec2(xl, y), c_mut, m.gpu_name[0] ? m.gpu_name : "GPU: -"); y += lh;
	hud_text(dl, font, fs, ImVec2(xl, y), c_mut, m.cpu_name[0] ? m.cpu_name : "CPU: -");
}
/* (UI-01n) the on-screen buttons (touch_controls.h, the layout window.c presses by): translucent, a held one lit; the
 * face buttons as the Vita's shapes, the D-pad's arms lit by direction, a stick's knob under its finger */
extern "C" int window_osb_state(float *size, float *alpha, int *preset, unsigned *held, unsigned *bits, float knob[4]);
extern "C" int window_osb_shown(void);
extern "C" void window_osb_apply_custom(OsbLayout *L, float w, float h, int mode);
extern "C" int window_osb_joy(float *bx, float *by);   /* v41 Mobile floating joystick base */   /* (SAVEDLG-TOUCH: they are a pad for the dialogs: render_frame keeps the gamepad flag while they show) */
static bool g_force_osb;   /* RECOMP_OVERLAY_DUMP_UI=osb: shown, nothing held */
/* v86 touch-button icon masks (ui/touch_icons.png, five 224px cells in a row:
 * katana, crossed katana, 3-/4-/8-blade shuriken -- make_touch_icons.py's
 * order): alpha coverage from Nelliel's reference sheet, tinted black over
 * the light button fill, in ImGui's font atlas like prompts_load below,
 * with the same three mip levels (224/112/56px a cell). One textured quad
 * per button, no per-frame allocation; if the atlas add ever fails the
 * vector glyphs in build_osb draw instead, so a button is never blank. */
enum { TI_KATANA, TI_CROSSED, TI_SHURIKEN3, TI_SHURIKEN4, TI_SHURIKEN8, TI_N };
static ImFontAtlasRectId g_touch_icons[3] = {ImFontAtlasRectId_Invalid, ImFontAtlasRectId_Invalid, ImFontAtlasRectId_Invalid};
static void touch_icons_load(void) {   /* once, in a frame, before the buttons draw */
	static bool tried; if (tried) return; tried = true;
	int w, h, n; unsigned char *px = stbi_load_from_memory(touch_icons_png, (int)sizeof touch_icons_png, &w, &h, &n, 1);
	if (!px) return;
	if (w != TI_N * 224 || h != 224) { stbi_image_free(px); return; }
	ImFontAtlas *atlas = ImGui::GetIO().Fonts;
	for (int l = 0; l < 3; l++) {
		if (l) {   /* each level half the one before, a pixel the mean of four (in place, as prompts_load) */
			for (int y = 0; y < h / 2; y++) for (int x = 0; x < w / 2; x++) { const unsigned char *q = px + 2 * y * w + 2 * x; px[y * (w / 2) + x] = (unsigned char)((q[0] + q[1] + q[w] + q[w + 1] + 2) / 4); }
			w /= 2; h /= 2;
		}
		ImFontAtlasRect r; g_touch_icons[l] = atlas->AddCustomRect(w, h, &r);
		if (g_touch_icons[l] == ImFontAtlasRectId_Invalid) break;
		ImTextureData *tex = atlas->TexData;
		ImFontAtlasTextureBlockConvert(px, ImTextureFormat_Alpha8, w, (unsigned char *)tex->GetPixelsAt(r.x, r.y), tex->Format, tex->GetPitch(), w, h);
	}
	stbi_image_free(px);
}
/* v87 grey-circle artwork (ui/touch_icons_gray.png, ten 256px RGBA cells:
 * Attack, Heavy, Skill 1, Skill 2, Aerial, Jump, Dash, Secret, Henshin, D-pad --
 * make_touch_icons_gray.py's order): Nelliel's supplied grey circles and
 * white artwork drawn as-is, one textured quad per button in the same font
 * atlas, three mip levels (256/128/64px a cell), no per-frame allocation.
 * If this atlas add ever fails, build_osb falls back to the v86 masks /
 * vector glyphs, so a button is never blank. */
enum { TG_ATTACK, TG_HEAVY, TG_SKILL1, TG_SKILL2, TG_AERIAL, TG_JUMP, TG_DASH, TG_SECRET, TG_HENSHIN, TG_DPAD, TG_FRANTIC, TG_N };
static ImFontAtlasRectId g_touch_icons_gray[3] = {ImFontAtlasRectId_Invalid, ImFontAtlasRectId_Invalid, ImFontAtlasRectId_Invalid};
static void touch_icons_gray_load(void) {   /* once, in a frame, before the buttons draw */
	static bool tried; if (tried) return; tried = true;
	int w, h, n; unsigned char *px = stbi_load_from_memory(touch_icons_gray_png, (int)sizeof touch_icons_gray_png, &w, &h, &n, 4);
	if (!px) return;
	if (w != TG_N * 256 || h != 256) { stbi_image_free(px); return; }
	ImFontAtlas *atlas = ImGui::GetIO().Fonts;
	for (int l = 0; l < 3; l++) {
		if (l) {   /* half size, alpha-weighted so transparent corners do not darken the rim (in place: a write never passes a read) */
			for (int y = 0; y < h / 2; y++) for (int x = 0; x < w / 2; x++) {
				const unsigned char *q = px + (2 * y * w + 2 * x) * 4; unsigned char *d = px + (y * (w / 2) + x) * 4;
				const int a0 = q[3], a1 = q[7], a2 = q[w * 4 + 3], a3 = q[w * 4 + 7], asum = a0 + a1 + a2 + a3;
				for (int ch = 0; ch < 3; ch++)
					d[ch] = asum ? (unsigned char)((q[ch] * a0 + q[4 + ch] * a1 + q[w * 4 + ch] * a2 + q[w * 4 + 4 + ch] * a3 + asum / 2) / asum) : 0;
				d[3] = (unsigned char)((asum + 2) / 4);
			}
			w /= 2; h /= 2;
		}
		ImFontAtlasRect r; g_touch_icons_gray[l] = atlas->AddCustomRect(w, h, &r);
		if (g_touch_icons_gray[l] == ImFontAtlasRectId_Invalid) break;
		ImTextureData *tex = atlas->TexData;
		ImFontAtlasTextureBlockConvert(px, ImTextureFormat_RGBA32, w * 4, (unsigned char *)tex->GetPixelsAt(r.x, r.y), tex->Format, tex->GetPitch(), w, h);
	}
	stbi_image_free(px);
}
static bool touch_icon_gray_rect(float size, ImFontAtlasRect *out) {   /* v88: the rect touch_icon_gray would draw at this size, so callers can decide before painting anything under the quad */
	const float fb = ImGui::GetIO().DisplayFramebufferScale.y, px = size * fb;
	int l = px > 170 ? 0 : px > 85 ? 1 : 2;   /* the smallest level about as big as the size drawn */
	while (l > 0 && g_touch_icons_gray[l] == ImFontAtlasRectId_Invalid) l--;
	ImFontAtlas *atlas = ImGui::GetIO().Fonts;
	return g_touch_icons_gray[l] != ImFontAtlasRectId_Invalid && atlas->GetCustomRect(g_touch_icons_gray[l], out);
}
static bool touch_icon_gray_ready(float size) { ImFontAtlasRect r; return touch_icon_gray_rect(size, &r); }
static bool touch_icon_gray(ImDrawList *dl, int k, ImVec2 c, float size, ImU32 col) {   /* grey cell k, size across, centred on c; false = v86 fallback */
	const float fb = ImGui::GetIO().DisplayFramebufferScale.y;
	ImFontAtlas *atlas = ImGui::GetIO().Fonts; ImFontAtlasRect r;
	if (!touch_icon_gray_rect(size, &r)) return false;
	const ImVec2 d((r.uv1.x - r.uv0.x) / TG_N, r.uv1.y - r.uv0.y), uv(r.uv0.x + k * d.x, r.uv0.y);
	const ImVec2 p(roundf((c.x - size * 0.5f) * fb) / fb, roundf((c.y - size * 0.5f) * fb) / fb);
	dl->AddImage(atlas->TexRef, p, ImVec2(p.x + size, p.y + size), uv, ImVec2(uv.x + d.x, uv.y + d.y), col);
	return true;
}
static bool touch_icon(ImDrawList *dl, int k, ImVec2 c, float size, ImU32 col) {   /* mask k, size across, centred on c; false = draw the vector fallback */
	const float fb = ImGui::GetIO().DisplayFramebufferScale.y, px = size * fb;
	int l = px > 150 ? 0 : px > 75 ? 1 : 2;   /* the smallest level about as big as the size drawn */
	while (l > 0 && g_touch_icons[l] == ImFontAtlasRectId_Invalid) l--;
	ImFontAtlas *atlas = ImGui::GetIO().Fonts; ImFontAtlasRect r;
	if (g_touch_icons[l] == ImFontAtlasRectId_Invalid || !atlas->GetCustomRect(g_touch_icons[l], &r)) return false;
	const ImVec2 d((r.uv1.x - r.uv0.x) / TI_N, r.uv1.y - r.uv0.y), uv(r.uv0.x + k * d.x, r.uv0.y);
	const ImVec2 p(roundf((c.x - size * 0.5f) * fb) / fb, roundf((c.y - size * 0.5f) * fb) / fb);
	dl->AddImage(atlas->TexRef, p, ImVec2(p.x + size, p.y + size), uv, ImVec2(uv.x + d.x, uv.y + d.y), col);
	return true;
}
/* v88 Macro Henshin box fill with the grey circle cut out of it: the box
 * (rounded, radius 0.45h) minus the circle fitted at its left, as two
 * concave pieces split on the circle centre's vertical, so no fill sits
 * under the opaque quad and box + circle + label fade together at ba
 * (the full-box fill composited under the quad exactly like the round
 * buttons did). Clockwise winding for the AA fringe; the caller keeps the
 * plain AddRectFilled when the atlas is unavailable or the resized box no
 * longer contains the circle. */
static void henshin_box_fill(ImDrawList *dl, const OsbCtrl &c, ImVec2 cc, float r, ImU32 col) {
	const float rad = c.h * 0.45f, x0 = c.x, y0 = c.y, x1 = c.x + c.w, y1 = c.y + c.h;
	const float PI = 3.14159265f;
	/* right piece: top edge, right corners, bottom edge, up the circle's
	 * right half (straight runs are the implicit edges between arc ends) */
	dl->PathLineTo(ImVec2(cc.x, y0));
	dl->PathArcTo(ImVec2(x1 - rad, y0 + rad), rad, -PI * 0.5f, 0.0f);
	dl->PathArcTo(ImVec2(x1 - rad, y1 - rad), rad, 0.0f, PI * 0.5f);
	dl->PathLineTo(ImVec2(cc.x, y1));
	dl->PathArcTo(cc, r, PI * 0.5f, -PI * 0.5f);
	dl->PathFillConcave(col);
	/* left crescent: down the circle's left half, bottom edge, left corners */
	dl->PathLineTo(ImVec2(cc.x, y0));
	dl->PathArcTo(cc, r, -PI * 0.5f, -PI * 1.5f);
	dl->PathLineTo(ImVec2(cc.x, y1));
	dl->PathArcTo(ImVec2(x0 + rad, y1 - rad), rad, PI * 0.5f, PI);
	dl->PathArcTo(ImVec2(x0 + rad, y0 + rad), rad, PI, PI * 1.5f);
	dl->PathFillConcave(col);
}
static void build_osb(ImDrawList *dl, bool preview) {
	float size = 1.0f, alpha = 1.0f, knob[4] = {0, 0, 0, 0}; int preset = OSB_LAYOUT_STANDARD; unsigned held = 0, bits = 0;
	bool shown = window_osb_state(&size, &alpha, &preset, &held, &bits, knob) != 0;
	if (g_force_osb || preview) {   /* a dump, or the Controls page's preview: the settings as they stand right now, not window.c's cache */
		shown = true; held = bits = 0;
		size = (float)settings_float("osb_size", 1.0);
		{ char av[32]; alpha = osb_alpha_parse(settings_str("osb_alpha", "0.5", av, sizeof av)); }
		char b[16]; preset = osb_layout_preset_parse(settings_str("osb_layout_preset", "standard", b, sizeof b));
		char m[16]; const int tm = osb_touch_mode_parse(settings_str("osb_touch_mode", "mobile", m, sizeof m));
		if (tm == OSB_TOUCH_MACRO) preset = OSB_LAYOUT_MACRO; else if (tm == OSB_TOUCH_MOBILE) preset = OSB_LAYOUT_MOBILE;
	}
	if (!shown || (g_intro && !preview)) return;
	touch_icons_load(); touch_icons_gray_load();   /* v86/v87: once; the masks + grey artwork the buttons below draw */
	const ImVec2 ds = ImGui::GetIO().DisplaySize;
	OsbLayout L; osb_layout_ex(&L, ds.x, ds.y, size, OSB_PLATFORM_MENU && !overlay_dialog_active(), preset);
	const int touch_mode = preset == OSB_LAYOUT_MACRO ? OSB_TOUCH_MACRO : preset == OSB_LAYOUT_MOBILE ? OSB_TOUCH_MOBILE : OSB_TOUCH_EMULATOR;
	window_osb_apply_custom(&L, ds.x, ds.y, touch_mode);
	if (preset == OSB_LAYOUT_MOBILE && !settings_int("osb_mobile_dpad", 1) && !settings_int("osb_edit", 0)) L.c[OSB_DPAD].w = L.c[OSB_DPAD].h = 0;   /* hidden D-pad (edit shows it to drag) */
	if (preset == OSB_LAYOUT_MOBILE && !preview) { float jx, jy; if (window_osb_joy(&jx, &jy)) { L.c[OSB_LSTICK].x = jx - L.c[OSB_LSTICK].w * 0.5f; L.c[OSB_LSTICK].y = jy - L.c[OSB_LSTICK].h * 0.5f; } }   /* floating base under the thumb */
	if (preview && settings_int("osb_edit", 0)) {   /* v109 editor: tap selects (gold ring below), drag moves with grab offset */
		static int drag_i = -1; static float grab_dx = 0, grab_dy = 0; const ImGuiIO &io = ImGui::GetIO();
		const float panel_top = ds.y - ImGui::GetFontSize() * 5.2f;   /* editor panel zone: its buttons own the tap */
		if (ImGui::IsMouseClicked(0) && !(g_editor_fs && io.MousePos.y > panel_top)) {
			drag_i = osb_hit_edit(&L, io.MousePos.x, io.MousePos.y);
			if (drag_i >= 0 && drag_i != OSB_MENU) {
				g_editor_sel = drag_i;
				grab_dx = L.c[drag_i].x + L.c[drag_i].w * 0.5f - io.MousePos.x;
				grab_dy = L.c[drag_i].y + L.c[drag_i].h * 0.5f - io.MousePos.y;
			} else drag_i = -1;
		}
		if (drag_i >= 0 && ImGui::IsMouseDown(0)) {
			char k[64], v[64];
			std::snprintf(k, sizeof k, "osb_pos_%s_%s", osb_touch_mode_name(touch_mode), osb_ctrl_name(drag_i));
			std::snprintf(v, sizeof v, "%.4f,%.4f", ds.x > 0 ? (io.MousePos.x + grab_dx) / ds.x : 0.5f, ds.y > 0 ? (io.MousePos.y + grab_dy) / ds.y : 0.5f);
			settings_set_str(k, v);
			window_osb_apply_custom(&L, ds.x, ds.y, touch_mode);
		}
		if (ImGui::IsMouseReleased(0) && drag_i >= 0) { drag_i = -1; if (!g_editor_fs) save_settings(); }
	}
	/* v51: the camera area is drawn in the control loop below (OSB_CAMERA), with its own pos/scale/alpha/label */
	const float u = L.unit, lw = u * 0.045f > 1.5f ? u * 0.045f : 1.5f;
	ImFont *font = ImGui::GetFont(); const float fs = u * 0.38f;
	auto label = [&](const OsbCtrl &c, ImU32 ink) {   /* v43: shrink to fit a scaled-down button */
		float f = fs; ImVec2 ts = font->CalcTextSizeA(f, FLT_MAX, 0.0f, c.label);
		if (ts.x > c.w * 0.92f && ts.x > 0) { f *= c.w * 0.92f / ts.x; ts = font->CalcTextSizeA(f, FLT_MAX, 0.0f, c.label); }
		dl->AddText(font, f, ImVec2(c.x + (c.w - ts.x) * 0.5f, c.y + (c.h - ts.y) * 0.5f), ink, c.label);
	};
	/* Senran v87 touch icons: Nelliel's grey-circle sheets -- Attack
	 * single katana, Heavy crossed katanas, Skill 1 4-blade shuriken,
	 * Skill 2 8-blade shuriken, Aerial two characters, Jump character +
	 * up arrow, Dash character + chevrons, Secret open scroll, Henshin
	 * tied scroll -- drawn as supplied (touch_icon_gray above, one quad
	 * each, white word label at the circle's foot). Block/Lock-on/Limit
	 * keep the v86 black-on-light vector glyphs; the v86 masks/glyphs
	 * double as the fallback if the grey atlas ever fails to load.
	 * Pressed feedback and hit areas are untouched; user/custom labels
	 * keep text only, Emulator face buttons keep the Vita shapes. (v88:
	 * the grey quad no longer sits on the v86 under-fill, so the opacity
	 * slider -- global x per-button -- is the alpha the eye gets.) */
	auto icon = [&](int kind, ImVec2 m, float s, ImU32 ink) {
		const float w = lw * 2.1f;
		switch (kind) {
		case 0: /* katana (Attack/Square): diagonal blade, guard, wrapped grip */
			dl->AddLine(ImVec2(m.x - s * 0.15f, m.y + s * 0.15f), ImVec2(m.x + s * 0.95f, m.y - s * 0.95f), ink, w * 1.3f);
			dl->AddLine(ImVec2(m.x + s * 0.95f, m.y - s * 0.95f), ImVec2(m.x + s * 0.55f, m.y - s * 0.95f), ink, w);
			dl->AddLine(ImVec2(m.x - s * 0.42f, m.y - s * 0.12f), ImVec2(m.x - s * 0.12f, m.y + s * 0.42f), ink, w * 1.2f);
			dl->AddLine(ImVec2(m.x - s * 0.28f, m.y + s * 0.28f), ImVec2(m.x - s * 0.85f, m.y + s * 0.85f), ink, w * 1.6f);
			break;
		case 1: /* aerial fallback: crossed katana */
			dl->AddLine(ImVec2(m.x - s * 0.3f, m.y + s * 0.3f), ImVec2(m.x + s * 0.95f, m.y - s * 0.95f), ink, w * 1.2f);
			dl->AddLine(ImVec2(m.x + s * 0.3f, m.y + s * 0.3f), ImVec2(m.x - s * 0.95f, m.y - s * 0.95f), ink, w * 1.2f);
			dl->AddLine(ImVec2(m.x - s * 0.55f, m.y + s * 0.05f), ImVec2(m.x - s * 0.05f, m.y + s * 0.55f), ink, w);
			dl->AddLine(ImVec2(m.x + s * 0.55f, m.y + s * 0.05f), ImVec2(m.x + s * 0.05f, m.y + s * 0.55f), ink, w);
			dl->AddLine(ImVec2(m.x - s * 0.35f, m.y + s * 0.35f), ImVec2(m.x - s * 0.85f, m.y + s * 0.85f), ink, w * 1.5f);
			dl->AddLine(ImVec2(m.x + s * 0.35f, m.y + s * 0.35f), ImVec2(m.x + s * 0.85f, m.y + s * 0.85f), ink, w * 1.5f);
			break;
		case 2: /* dash (Circle): bold running figure */
			dl->AddCircleFilled(ImVec2(m.x + s * 0.42f, m.y - s * 0.72f), s * 0.2f, ink, 16);
			dl->AddLine(ImVec2(m.x + s * 0.3f, m.y - s * 0.45f), ImVec2(m.x - s * 0.05f, m.y + s * 0.05f), ink, w * 1.25f);
			dl->AddLine(ImVec2(m.x + s * 0.18f, m.y - s * 0.3f), ImVec2(m.x + s * 0.72f, m.y - s * 0.02f), ink, w);
			dl->AddLine(ImVec2(m.x + s * 0.12f, m.y - s * 0.22f), ImVec2(m.x - s * 0.48f, m.y - s * 0.02f), ink, w);
			dl->AddLine(ImVec2(m.x - s * 0.05f, m.y + s * 0.05f), ImVec2(m.x + s * 0.48f, m.y + s * 0.42f), ink, w * 1.15f);
			dl->AddLine(ImVec2(m.x + s * 0.48f, m.y + s * 0.42f), ImVec2(m.x + s * 0.42f, m.y + s * 0.88f), ink, w * 1.15f);
			dl->AddLine(ImVec2(m.x - s * 0.05f, m.y + s * 0.05f), ImVec2(m.x - s * 0.62f, m.y + s * 0.48f), ink, w * 1.15f);
			dl->AddLine(ImVec2(m.x - s * 0.62f, m.y + s * 0.48f), ImVec2(m.x - s * 0.92f, m.y + s * 0.42f), ink, w * 1.15f);
			break;
		case 3: /* jump (Cross): bold leaping figure over a chevron */
			dl->AddCircleFilled(ImVec2(m.x + s * 0.18f, m.y - s * 0.78f), s * 0.19f, ink, 16);
			dl->AddLine(ImVec2(m.x + s * 0.08f, m.y - s * 0.52f), ImVec2(m.x - s * 0.12f, m.y + s * 0.02f), ink, w * 1.2f);
			dl->AddLine(ImVec2(m.x + s * 0.02f, m.y - s * 0.38f), ImVec2(m.x + s * 0.66f, m.y - s * 0.66f), ink, w);
			dl->AddLine(ImVec2(m.x - s * 0.02f, m.y - s * 0.3f), ImVec2(m.x - s * 0.62f, m.y - s * 0.08f), ink, w);
			dl->AddLine(ImVec2(m.x - s * 0.12f, m.y + s * 0.02f), ImVec2(m.x + s * 0.42f, m.y + s * 0.34f), ink, w * 1.1f);
			dl->AddLine(ImVec2(m.x + s * 0.42f, m.y + s * 0.34f), ImVec2(m.x + s * 0.78f, m.y + s * 0.28f), ink, w * 1.1f);
			dl->AddLine(ImVec2(m.x - s * 0.12f, m.y + s * 0.02f), ImVec2(m.x - s * 0.5f, m.y + s * 0.48f), ink, w * 1.1f);
			dl->AddLine(ImVec2(m.x - s * 0.5f, m.y + s * 0.48f), ImVec2(m.x - s * 0.82f, m.y + s * 0.42f), ink, w * 1.1f);
			dl->AddLine(ImVec2(m.x - s * 0.55f, m.y + s * 0.88f), ImVec2(m.x, m.y + s * 0.62f), ink, w);
			dl->AddLine(ImVec2(m.x, m.y + s * 0.62f), ImVec2(m.x + s * 0.55f, m.y + s * 0.88f), ink, w);
			break;
		case 4: /* henshin fallback (L): four-point shuriken */
			for (int r2 = 0; r2 < 4; r2++) {
				const float a = r2 * 1.5707963f + 0.7853982f, ca = std::cos(a), sa = std::sin(a);
				dl->AddTriangleFilled(ImVec2(m.x + ca * s, m.y + sa * s),
					ImVec2(m.x + ca * s * 0.25f - sa * s * 0.3f, m.y + sa * s * 0.25f + ca * s * 0.3f),
					ImVec2(m.x + ca * s * 0.25f + sa * s * 0.3f, m.y + sa * s * 0.25f - ca * s * 0.3f), ink);
			}
			dl->AddCircleFilled(m, s * 0.18f, ink, 12);
			break;
		case 5: /* guard/block (R): shield */
			dl->AddLine(ImVec2(m.x - s * 0.65f, m.y - s * 0.8f), ImVec2(m.x + s * 0.65f, m.y - s * 0.8f), ink, w * 1.3f);
			dl->AddLine(ImVec2(m.x - s * 0.65f, m.y - s * 0.8f), ImVec2(m.x - s * 0.65f, m.y + s * 0.1f), ink, w * 1.3f);
			dl->AddLine(ImVec2(m.x + s * 0.65f, m.y - s * 0.8f), ImVec2(m.x + s * 0.65f, m.y + s * 0.1f), ink, w * 1.3f);
			dl->AddLine(ImVec2(m.x - s * 0.65f, m.y + s * 0.1f), ImVec2(m.x, m.y + s * 0.9f), ink, w * 1.3f);
			dl->AddLine(ImVec2(m.x + s * 0.65f, m.y + s * 0.1f), ImVec2(m.x, m.y + s * 0.9f), ink, w * 1.3f);
			break;
		case 6: /* lock-on: crosshair */
			dl->AddCircle(m, s * 0.62f, ink, 24, w);
			dl->AddLine(ImVec2(m.x - s, m.y), ImVec2(m.x - s * 0.3f, m.y), ink, w);
			dl->AddLine(ImVec2(m.x + s * 0.3f, m.y), ImVec2(m.x + s, m.y), ink, w);
			dl->AddLine(ImVec2(m.x, m.y - s), ImVec2(m.x, m.y - s * 0.3f), ink, w);
			dl->AddLine(ImVec2(m.x, m.y + s * 0.3f), ImVec2(m.x, m.y + s), ink, w);
			dl->AddCircleFilled(m, w * 0.8f, ink, 12);
			break;
		case 7: /* Ninja Art: spark star */
			for (int r2 = 0; r2 < 4; r2++) {
				const float a = r2 * 1.5707963f, ca = std::cos(a), sa = std::sin(a);
				dl->AddTriangleFilled(ImVec2(m.x + ca * s, m.y + sa * s),
					ImVec2(m.x - sa * s * 0.22f, m.y + ca * s * 0.22f),
					ImVec2(m.x + sa * s * 0.22f, m.y - ca * s * 0.22f), ink);
			}
			break;
		case 9: /* Ninja Art 2: four-point spark */
			for (int r2 = 0; r2 < 4; r2++) {
				const float a = r2 * 1.5707963f + 0.7853982f, ca = std::cos(a), sa = std::sin(a);
				dl->AddTriangleFilled(ImVec2(m.x + ca * s, m.y + sa * s),
					ImVec2(m.x - sa * s * 0.3f, m.y + ca * s * 0.3f),
					ImVec2(m.x + sa * s * 0.3f, m.y - ca * s * 0.3f), ink);
			}
			dl->AddCircleFilled(m, s * 0.16f, ink, 12);
			break;
		default: /* limit break / Ninja Art 3: burst ring */
			dl->AddCircle(m, s * 0.55f, ink, 24, w * 1.2f);
			for (int r2 = 0; r2 < 8; r2++) {
				const float a = r2 * 0.7853982f, ca = std::cos(a), sa = std::sin(a);
				dl->AddLine(ImVec2(m.x + ca * s * 0.7f, m.y + sa * s * 0.7f), ImVec2(m.x + ca * s, m.y + sa * s), ink, w);
			}
			break;
		}
	};
	auto icon_kind = [](int i) {   /* vector glyph / mask fallback, by control */
		switch (i) {
		case OSB_SQUARE: return 0; case OSB_TRIANGLE: return 0; case OSB_CIRCLE: return 2;
		case OSB_CROSS: return 3; case OSB_L: return 4; case OSB_R: return 5;
		case OSB_LOCKON: return 6; case OSB_NA1: return 4; case OSB_NA2: return 9; case OSB_NA3: return 8;
		case OSB_AERIAL: return 1; case OSB_LIMIT: return 8; default: return -1;
		}
	};
	auto mask_kind = [](int i) -> int {   /* v86 mask fallback if the v87 grey atlas fails (-1: vector only) */
		switch (i) {
		case OSB_SQUARE: case OSB_TRIANGLE: return TI_KATANA;
		case OSB_AERIAL: case OSB_FRANTIC: return TI_CROSSED;
		case OSB_NA1: return TI_SHURIKEN4; case OSB_NA2: case OSB_NA3: return TI_SHURIKEN8;
		default: return -1;
		}
	};
	auto gray_kind = [](int i) -> int {   /* v87 grey-circle cell, by control (-1: v86 look) */
		switch (i) {
		case OSB_SQUARE: return TG_ATTACK; case OSB_TRIANGLE: return TG_HEAVY;
		case OSB_NA1: return TG_SKILL1; case OSB_NA2: return TG_SKILL2; case OSB_NA3: return TG_SECRET;
		case OSB_AERIAL: return TG_AERIAL; case OSB_FRANTIC: return TG_FRANTIC; case OSB_CROSS: return TG_JUMP; case OSB_CIRCLE: return TG_DASH;
		case OSB_L: return TG_HENSHIN;
		default: return -1;
		}
	};
	auto label_low = [&](const OsbCtrl &c, ImU32 ink, bool shadow = false) {   /* v86/v87: the word at the circle's foot */
		float f = fs * 0.58f; ImVec2 ts = font->CalcTextSizeA(f, FLT_MAX, 0.0f, c.label);
		if (ts.x > c.w * 0.92f && ts.x > 0) { f *= c.w * 0.92f / ts.x; ts = font->CalcTextSizeA(f, FLT_MAX, 0.0f, c.label); }
		const ImVec2 tp(c.x + (c.w - ts.x) * 0.5f, c.y + c.h - ts.y - c.h * 0.04f);
		if (shadow) dl->AddText(font, f, ImVec2(tp.x + 1.0f, tp.y + 1.0f), IM_COL32(0, 0, 0, (ink >> 24) * 3 / 4), c.label);
		dl->AddText(font, f, tp, ink, c.label);
	};
	for (int i = 0; i < OSB_N; i++) {
		const OsbCtrl &c = L.c[i]; const bool on = (held >> i) & 1u;
		if (c.w <= 0.0f) continue;
		const float ba = osb_alpha_edit_floor(osb_btn_alpha(alpha, c.alpha > 0.0f ? c.alpha : 1.0f), settings_int("osb_edit", 0));   /* v89: edit drag floor 35%, gameplay exact */   /* v86: global x per-button (cached in apply_custom; Aerial included) */
		const auto A = [ba](int a) { return osb_alpha_byte(a, ba); };   /* v88: every layer base x ba (touch_controls.h) */
		/* v86: action buttons are black on white/light (pressed stays light,
		 * a grey-blue fill and a thicker black edge); sticks, D-pad, menu and
		 * user macro slots keep their dark/teal look exactly as before. */
		const bool cust = i >= OSB_CUSTOM0 && i < OSB_CUSTOM0 + OSB_CUSTOM_N;   /* v86 range by count: OSB_AERIAL after OSB_CAMERA is not a custom slot */
		const bool light = !cust && i != OSB_DPAD && i != OSB_LSTICK && i != OSB_RSTICK && i != OSB_MENU;
		const ImU32 fill = light ? IM_COL32(248, 248, 250, A(OSB_FILL_ALPHA_BASE)) : IM_COL32(18, 18, 22, A(150));
		const ImU32 lit = light ? IM_COL32(202, 212, 226, A(OSB_LIT_ALPHA_BASE)) : IM_COL32(255, 255, 255, A(135));
		const ImU32 edge = light ? IM_COL32(18, 18, 22, A(OSB_EDGE_ALPHA_BASE)) : IM_COL32(255, 255, 255, A(72));
		const ImU32 ink = light ? IM_COL32(12, 12, 16, A(OSB_INK_ALPHA_BASE)) : IM_COL32(255, 255, 255, A(245));
		const ImVec2 mid(c.x + c.w * 0.5f, c.y + c.h * 0.5f);
		if (i == OSB_CAMERA) continue;   /* v57 bisect: area camera tidak digambar */
		if (i == OSB_DPAD) {   /* v87: Nelliel's centred 4-blade shuriken; hit zones/bits unchanged */
			const float side = c.w < c.h ? c.w : c.h;
			const unsigned dirs = bits & (OSB_BIT_UP | OSB_BIT_DOWN | OSB_BIT_LEFT | OSB_BIT_RIGHT);
			/* v88: no under-fill and no circle body, so the shuriken's base
			 * matches the light fill/lit bases (205/238), not the grey
			 * circles' 255 -- at 255 it read stronger than every other
			 * button at the same slider value. Zones/bits unchanged. */
			if (touch_icon_gray(dl, TG_DPAD, mid, side,
					dirs ? IM_COL32(178, 205, 255, A(OSB_DPAD_LIT_ALPHA_BASE))
					     : IM_COL32(255, 255, 255, A(OSB_DPAD_ALPHA_BASE)))) {
				/* pressed feedback: a lit arrowhead on each held blade */
				const float r = side * 0.5f, s = side * 0.085f;
				const ImU32 mark = IM_COL32(255, 214, 90, A(245));
				if (dirs & OSB_BIT_UP) dl->AddTriangleFilled(ImVec2(mid.x, mid.y - r * 0.98f), ImVec2(mid.x - s, mid.y - r * 0.72f), ImVec2(mid.x + s, mid.y - r * 0.72f), mark);
				if (dirs & OSB_BIT_DOWN) dl->AddTriangleFilled(ImVec2(mid.x, mid.y + r * 0.98f), ImVec2(mid.x - s, mid.y + r * 0.72f), ImVec2(mid.x + s, mid.y + r * 0.72f), mark);
				if (dirs & OSB_BIT_LEFT) dl->AddTriangleFilled(ImVec2(mid.x - r * 0.98f, mid.y), ImVec2(mid.x - r * 0.72f, mid.y - s), ImVec2(mid.x - r * 0.72f, mid.y + s), mark);
				if (dirs & OSB_BIT_RIGHT) dl->AddTriangleFilled(ImVec2(mid.x + r * 0.98f, mid.y), ImVec2(mid.x + r * 0.72f, mid.y - s), ImVec2(mid.x + r * 0.72f, mid.y + s), mark);
			} else {   /* atlas failed: the v86 plus, each arm lit by its direction */
				const float a = u * 0.5f < c.w / 3.0f ? u * 0.5f : c.w / 3.0f;
				const struct { float x0, y0, x1, y1; unsigned bit; } arm[4] = {
					{mid.x - a, c.y, mid.x + a, mid.y - a, OSB_BIT_UP}, {mid.x - a, mid.y + a, mid.x + a, c.y + c.h, OSB_BIT_DOWN},
					{c.x, mid.y - a, mid.x - a, mid.y + a, OSB_BIT_LEFT}, {mid.x + a, mid.y - a, c.x + c.w, mid.y + a, OSB_BIT_RIGHT}};
				dl->AddRectFilled(ImVec2(mid.x - a, mid.y - a), ImVec2(mid.x + a, mid.y + a), fill);
				for (const auto &r : arm) {
					dl->AddRectFilled(ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y1), (bits & r.bit) ? lit : fill, u * 0.12f);
					dl->AddRect(ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y1), edge, u * 0.12f, 0, lw);
					const ImVec2 cm((r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f); const float s = u * 0.16f;
					if (r.bit == OSB_BIT_UP) dl->AddTriangleFilled(ImVec2(cm.x, cm.y - s), ImVec2(cm.x - s, cm.y + s * 0.6f), ImVec2(cm.x + s, cm.y + s * 0.6f), ink);
					if (r.bit == OSB_BIT_DOWN) dl->AddTriangleFilled(ImVec2(cm.x, cm.y + s), ImVec2(cm.x + s, cm.y - s * 0.6f), ImVec2(cm.x - s, cm.y - s * 0.6f), ink);
					if (r.bit == OSB_BIT_LEFT) dl->AddTriangleFilled(ImVec2(cm.x - s, cm.y), ImVec2(cm.x + s * 0.6f, cm.y + s), ImVec2(cm.x + s * 0.6f, cm.y - s), ink);
					if (r.bit == OSB_BIT_RIGHT) dl->AddTriangleFilled(ImVec2(cm.x + s, cm.y), ImVec2(cm.x - s * 0.6f, cm.y - s), ImVec2(cm.x - s * 0.6f, cm.y + s), ink);
				}
			}
		} else if (i == OSB_LSTICK || i == OSB_RSTICK) {   /* the ring, and the knob where the finger is (clamped to the ring) */
			const float r = c.w * 0.5f; const int k = i == OSB_RSTICK;
			const bool mob_joy = preset == OSB_LAYOUT_MOBILE && i == OSB_LSTICK;   /* WuWa: big translucent ring */
			dl->AddCircleFilled(mid, r, mob_joy ? IM_COL32(16, 18, 24, A(42)) : fill, 32); /* v54: 48->32 segmen */
			dl->AddCircle(mid, r, mob_joy ? IM_COL32(255, 255, 255, A(80)) : edge, 32, lw);
			ImVec2 kp = mid;
			if (on) { float dx = knob[2 * k] - mid.x, dy = knob[2 * k + 1] - mid.y; const float d = std::sqrt(dx * dx + dy * dy), lim = r - u * 0.55f; if (d > lim && d > 0) { dx *= lim / d; dy *= lim / d; } kp = ImVec2(mid.x + dx, mid.y + dy); }
			dl->AddCircleFilled(kp, u * 0.55f, on ? lit : IM_COL32(255, 255, 255, A(60)), 32); dl->AddCircle(kp, u * 0.55f, edge, 32, lw);
		} else if (c.round) {   /* a round button with its icon */
			const float r = c.w * 0.5f, s = u * 0.2f < r * 0.45f ? u * 0.2f : r * 0.45f;   /* v43 scaled button */
			/* v44: a user label on a button replaces its icon/word (defaults keep the design) */
			static const char *const def_lab[] = {"Triangle", "Circle", "Cross", "Square", "Attack", "Heavy", "Dash", "Jump", "NA1", "NA2", "NA3", "Skill 1", "Skill 2", "Secret", "Aerial", "Frantic", "Tenshin", "Block", "Lock", "L", "R"};
			bool user_lab = c.label[0] != 0;
			for (const char *d : def_lab) if (!std::strcmp(c.label, d)) user_lab = false;
			const bool emu = preset != OSB_LAYOUT_MOBILE && preset != OSB_LAYOUT_MACRO;
			/* v88: decide the grey quad before painting under it. The v87
			 * artwork is opaque in its cell, so the v86 light under-fill
			 * composited with it (50% slider read ~70%, 15% read ~25%);
			 * when the quad will draw, the under-fill is skipped and the
			 * artwork/pressed tint/label fade at exactly ba. The edge ring
			 * below is kept either way; atlas failure keeps the full v86
			 * fill + mask/glyph stack. Custom/user labels and the Emulator
			 * Vita shapes never take the grey quad, so they keep the fill. */
			const int gk = !cust && !user_lab && i != OSB_MENU
					&& !(emu && i >= OSB_TRIANGLE && i <= OSB_SQUARE) ? gray_kind(i) : -1;
			const bool gray_ready = gk >= 0 && touch_icon_gray_ready(c.w);
			if (osb_underfill_drawn(gray_ready))
				dl->AddCircleFilled(mid, r, on ? lit : cust ? IM_COL32(12, 42, 40, A(165)) : fill, 32);
			dl->AddCircle(mid, r, edge, 32, on && light ? lw * 1.9f : lw);   /* v86 pressed: light fill, heavier black edge */
			if (cust || user_lab) label(c, ink);   /* user/custom labels stay text-only, exactly as before */
			else if (i == OSB_MENU) {
				for (int row = -1; row <= 1; row++) {
					const float y = mid.y + row * s * 0.75f;
					dl->AddLine(ImVec2(mid.x - s, y), ImVec2(mid.x + s, y), ink, lw);
					dl->AddCircleFilled(ImVec2(mid.x + (row == 0 ? s : -s) * 0.45f, y), lw * 1.05f, ink, 12);
				}
			} else if (emu && i >= OSB_TRIANGLE && i <= OSB_SQUARE) {   /* Emulator: the Vita shape alone, black on light */
				const float q = r * 0.52f;
				if (i == OSB_TRIANGLE) dl->AddTriangle(ImVec2(mid.x, mid.y - q), ImVec2(mid.x - q * 0.92f, mid.y + q * 0.78f), ImVec2(mid.x + q * 0.92f, mid.y + q * 0.78f), ink, lw * 1.7f);
				else if (i == OSB_CIRCLE) dl->AddCircle(mid, q, ink, 28, lw * 1.7f);
				else if (i == OSB_CROSS) { dl->AddLine(ImVec2(mid.x - q, mid.y - q), ImVec2(mid.x + q, mid.y + q), ink, lw * 1.7f); dl->AddLine(ImVec2(mid.x + q, mid.y - q), ImVec2(mid.x - q, mid.y + q), ink, lw * 1.7f); }
				else dl->AddRect(ImVec2(mid.x - q, mid.y - q), ImVec2(mid.x + q, mid.y + q), ink, 0.0f, 0, lw * 1.7f);
			} else {   /* Macro/Mobile action button */
				const int mk = mask_kind(i), ik = icon_kind(i);
				/* v87: the supplied grey circle fills the button exactly;
				 * pressed tints it blue-grey (the thicker edge above too).
				 * v88: no under-fill beneath it (gray_ready above), so the
				 * quad + white label + shadow fade at exactly ba. */
				const bool gray = gk >= 0 && touch_icon_gray(dl, gk, mid, c.w,
					on ? IM_COL32(178, 205, 255, A(OSB_GREY_ALPHA_BASE))
					   : IM_COL32(255, 255, 255, A(OSB_GREY_ALPHA_BASE)));
				if (!gray) {   /* v86 fallback: black mask/glyph above the label */
					const float frac = i == OSB_SQUARE ? 0.78f : i == OSB_TRIANGLE ? 0.60f : i == OSB_AERIAL ? 0.68f : 0.76f;
					const ImVec2 ic(mid.x, mid.y - r * (mk == TI_KATANA ? 0.10f : mk == TI_CROSSED ? 0.12f : 0.20f));
					if (mk < 0 || !touch_icon(dl, mk, ic, c.w * frac, ink))
						if (ik >= 0) icon(ik, ic, r * (i == OSB_SQUARE ? 0.58f : i == OSB_TRIANGLE ? 0.40f : 0.50f), ink);
				}
				label_low(c, gray ? IM_COL32(255, 255, 255, A(OSB_GREY_ALPHA_BASE)) : ink, gray);
			}
		} else {   /* L, R, Select, Start, Lock-on, Limit: light rounded box, black name, glyph at the left */
			/* v87 Macro Henshin: the tied-scroll grey circle fitted into the
			 * left of its unchanged L box, name in the space beside it; a
			 * custom label keeps text only, Emulator L keeps the v86 look.
			 * v88: decided before the fill, and the fill is cut around the
			 * circle (henshin_box_fill) so box + circle + label fade
			 * together at ba instead of compositing under the opaque quad;
			 * atlas failure / a box resized too narrow to contain the
			 * circle keeps the plain v86/v87 box fill. */
			static const char *const def_lab2[] = {"Tenshin", "L", "R", "Block", "Lock", "Lock-on", "Limit", "Limit Break", "Select", "Start"};
			bool user_lab2 = c.label[0] != 0;
			for (const char *d : def_lab2) if (!std::strcmp(c.label, d)) user_lab2 = false;
			const ImVec2 hcc(c.x + c.h * 0.52f, mid.y);
			const float hr = c.h * 0.48f;
			const bool henshin_ready = preset == OSB_LAYOUT_MACRO && i == OSB_L && !user_lab2
					&& touch_icon_gray_ready(c.h * 0.96f);
			if (henshin_ready && hcc.x - hr >= c.x && hcc.x + hr <= c.x + c.w)
				henshin_box_fill(dl, c, hcc, hr, on ? lit : fill);
			else dl->AddRectFilled(ImVec2(c.x, c.y), ImVec2(c.x + c.w, c.y + c.h), on ? lit : fill, c.h * 0.45f);
			dl->AddRect(ImVec2(c.x, c.y), ImVec2(c.x + c.w, c.y + c.h), edge, c.h * 0.45f, 0, on && light ? lw * 1.9f : lw);
			const bool henshin = henshin_ready &&
				touch_icon_gray(dl, TG_HENSHIN, hcc, c.h * 0.96f,
					on ? IM_COL32(178, 205, 255, A(OSB_GREY_ALPHA_BASE))
					   : IM_COL32(255, 255, 255, A(OSB_GREY_ALPHA_BASE)));
			if (henshin) {
				float f = fs; ImVec2 ts = font->CalcTextSizeA(f, FLT_MAX, 0.0f, c.label);
				const float avail = c.w - c.h * 1.05f;
				if (ts.x > avail && ts.x > 0) { f *= avail / ts.x; ts = font->CalcTextSizeA(f, FLT_MAX, 0.0f, c.label); }
				dl->AddText(font, f, ImVec2(c.x + c.h * 1.05f + (avail - ts.x) * 0.5f, c.y + (c.h - ts.y) * 0.5f), ink, c.label);
			} else {
				const int ik = icon_kind(i);
				if (!user_lab2 && ik >= 0 && c.w > c.h * 1.6f) icon(ik, ImVec2(c.x + c.h * 0.55f, mid.y), c.h * 0.3f, ink);
				label(c, ink);
			}
		}
		if ((i == OSB_DPAD || i == OSB_LSTICK || i == OSB_RSTICK) && c.label[0]) label(c, ink);   /* v44: their user label (default is empty) */
	}
	if (preview && g_editor_fs && g_editor_sel >= 0 && g_editor_sel < OSB_N && L.c[g_editor_sel].w > 0) {
		const OsbCtrl &c = L.c[g_editor_sel];   /* v109 gold selection ring */
		const ImVec2 mid(c.x + c.w * 0.5f, c.y + c.h * 0.5f);
		const float r = (c.w > c.h ? c.w : c.h) * 0.5f + L.unit * 0.12f;
		dl->AddCircle(mid, r, IM_COL32(255, 205, 80, 255), 48, L.unit * 0.07f > 3.0f ? L.unit * 0.07f : 3.0f);
		dl->AddCircle(mid, r + L.unit * 0.07f, IM_COL32(255, 170, 40, 110), 48, 2.0f);
	}
}
/* v109 fullscreen layout editor (J-Stars shape): buttons over the
 * visible game (v111, no backdrop), bottom panel - name 100% + / Reset / Cancel / Save. Reset
 * stages the mode's default layout (pos+scale cleared); Cancel restores
 * the entry snapshot exactly; Save persists. Labels/macros/opacity and
 * the other modes are never touched. */
static void build_editor(void) {
	ImGuiIO &io = ImGui::GetIO();
	const float em = ImGui::GetFontSize(), dw = io.DisplaySize.x, dh = io.DisplaySize.y;
	ImDrawList *bgdl = ImGui::GetBackgroundDrawList();
	/* v111: no backdrop -- buttons are placed over the visible game */
	build_osb(bgdl, true);
	{	/* hint, top centre */
		const char *hint = ui_tr("ctrl.editor_hint");
		const ImVec2 ts = ImGui::CalcTextSize(hint);
		bgdl->AddRectFilled(ImVec2(dw * 0.5f - ts.x * 0.5f - em, em * 0.4f), ImVec2(dw * 0.5f + ts.x * 0.5f + em, em * 0.4f + ts.y + em * 0.7f), IM_COL32(20, 14, 10, 215), em * 0.4f);
		bgdl->AddText(ImVec2(dw * 0.5f - ts.x * 0.5f, em * 0.75f), IM_COL32(255, 240, 210, 255), hint);
	}
	/* selected button name + scale */
	char cur[16]; const int mode = osb_touch_mode_parse(settings_str("osb_touch_mode", "mobile", cur, sizeof cur));
	const int preset = mode == OSB_TOUCH_MACRO ? OSB_LAYOUT_MACRO : mode == OSB_TOUCH_MOBILE ? OSB_LAYOUT_MOBILE : osb_layout_preset_parse(settings_str("osb_layout_preset", "standard", cur, sizeof cur));
	OsbLayout L; osb_layout_ex(&L, dw, dh, (float)settings_float("osb_size", 1.0), 1, preset);
	window_osb_apply_custom(&L, dw, dh, mode);
	if (g_editor_sel < 0 || g_editor_sel >= OSB_N || L.c[g_editor_sel].w <= 0) { g_editor_sel = 0; while (g_editor_sel < OSB_N && L.c[g_editor_sel].w <= 0) g_editor_sel++; }
	const char *sel_label = g_editor_sel < OSB_N && L.c[g_editor_sel].label[0] ? L.c[g_editor_sel].label : osb_ctrl_name(g_editor_sel);
	char sk[64]; std::snprintf(sk, sizeof sk, "osb_scale_%s_%s", osb_touch_mode_name(mode), osb_ctrl_name(g_editor_sel));
	float sc = (float)settings_float(sk, 1.0); if (!(sc >= 0.5f)) sc = sc > 0 ? 0.5f : 1.0f; if (sc > 2.0f) sc = 2.0f;
	const float pw = em * 30.0f < dw * 0.92f ? em * 30.0f : dw * 0.92f, ph = em * 4.6f;
	ImGui::SetNextWindowPos(ImVec2(dw * 0.5f, dh - em * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 1.0f));
	ImGui::SetNextWindowSize(ImVec2(pw, ph), ImGuiCond_Always);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, ui::with_alpha(ui::surface, 0.94f));
	ImGui::Begin("##layout_editor", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
	ImGui::PopStyleColor();
	{	/* - name 100% + */
		char mid[96]; std::snprintf(mid, sizeof mid, "%s  %d%%", sel_label, (int)lroundf(sc * 100.0f));
		const float bw = em * 3.2f, mw = ImGui::CalcTextSize(mid).x + em * 2.0f;
		ImGui::SetCursorPosX((pw - (bw * 2 + mw + em * 1.2f)) * 0.5f);
		if (ImGui::Button("-##edminus", ImVec2(bw, 0))) { settings_set_float(sk, osb_editor_scale_step(sc, -1)); }
		ImGui::SameLine(0, em * 0.6f);
		ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(mid);
		ImGui::SameLine(0, em * 0.6f);
		if (ImGui::Button("+##edplus", ImVec2(bw, 0))) { settings_set_float(sk, osb_editor_scale_step(sc, 1)); }
	}
	{	/* Reset / Cancel / Save */
		const float bw = (pw - em * 4.4f) / 3.0f;
		if (ImGui::Button(ui_tr("ctrl.editor_reset"), ImVec2(bw, 0))) {
			for (int i = 0; i < OSB_N; i++) { char k[64];
				std::snprintf(k, sizeof k, "osb_pos_%s_%s", osb_touch_mode_name(mode), osb_ctrl_name(i)); settings_set_str(k, "");
				std::snprintf(k, sizeof k, "osb_scale_%s_%s", osb_touch_mode_name(mode), osb_ctrl_name(i)); settings_set_str(k, ""); }
		}
		ImGui::SameLine(0, em * 0.6f);
		if (ImGui::Button(ui_tr("ctrl.editor_cancel"), ImVec2(bw, 0))) editor_end(false);
		ImGui::SameLine(0, em * 0.6f);
		if (ui::primary_button(ui_tr("ctrl.editor_save"), ImVec2(bw, 0))) editor_end(true);
	}
	ImGui::End();
}
/* (UI-02a) the player's controller: its SDL type (-1: none), for the names in a hint */
static int player_pad_type(void) {
	int n = 0; SDL_JoystickID *ids = SDL_GetGamepads(&n);
	const int type = ids && n > 0 ? (int)SDL_GetGamepadTypeForID(ids[0]) : -1;
	SDL_free(ids);
	return type;
}
static bool steam_deck(void) { const char *d = std::getenv("SteamDeck"); return d && !strcmp(d, "1"); }
/* a touch screen is there (SDL's direct touch devices; RECOMP_OVERLAY_DUMP_TOUCH=1: as if, for a dump) */
static bool touch_screen_present(void) {
	if (std::getenv("RECOMP_OVERLAY_DUMP_TOUCH") && atoi(std::getenv("RECOMP_OVERLAY_DUMP_TOUCH"))) return true;
	int n = 0; bool any = false; SDL_TouchID *t = SDL_GetTouchDevices(&n);
	for (int i = 0; t && i < n; i++) any |= SDL_GetTouchDeviceType(t[i]) == SDL_TOUCH_DEVICE_DIRECT;
	SDL_free(t);
	return any;
}
extern "C" int window_osb_mode(void);   /* (UI-02e: the hint names the off switch while they can show) */
/* (UI-02a, HINT-01) the game's first hint: every way to open the menu, this player's first (menu_hint.h) */
static void menu_hint_body(char *body, size_t n) {
#ifdef __ANDROID__
	/* (v12) the phone's ways in, in the menu's language: the on-screen menu button / Back, a controller's
	 * pair, and where the on-screen buttons are set (menu_hint.h's keyboard/mouse lines are not the phone's) */
	snprintf(body, n, "%s\n%s", ui_tr("hint.android_touch"), ui_tr("hint.android_pad"));
	if (window_osb_mode() != OSB_OFF) snprintf(body + strlen(body), n > strlen(body) ? n - strlen(body) : 0, "\n%s", ui_tr("hint.android_osb"));
	return;
#endif
	const bool dump = !g_has_window;   /* (a dump: as a desktop with a keyboard and a mouse) */
	const char *dp = std::getenv("RECOMP_OVERLAY_DUMP_NOPAD");   /* (a dump as on a PC without a controller) */
	const bool pad = SDL_HasGamepad() && !(dp && *dp == '1'), touch = touch_screen_present();
	menu_hint_text(body, n, dump || SDL_HasKeyboard(), dump || SDL_HasMouse(), pad ? player_pad_type() : -1, steam_deck(), touch, touch && !pad && window_osb_mode() != OSB_OFF);
}
static void menu_hint_toast(void) {
	char body[224]; menu_hint_body(body, sizeof body);
	overlay_toast_titled("Menu", body, TOAST_S);
}
/* (HINT-01) a controller connected while the game runs: a short note with its own buttons for the menu (window.c's
 * SDL_EVENT_GAMEPAD_ADDED; the pads already there at the start are announced in the first seconds too -- not those) */
static std::atomic<int> g_pad_hint_req;
static double g_pad_hint_from = -1;   /* (the first windowed frame's time + 3 s) */
extern "C" void overlay_pad_added(void) { g_pad_hint_req = 1; }
static void pad_hint_maybe(double t) {
	if (g_pad_hint_from < 0) g_pad_hint_from = t + 3.0;
	if (!g_pad_hint_req.exchange(0) || t < g_pad_hint_from || g_intro) return;
	char line[96]; menu_hint_pad_line(line, sizeof line, player_pad_type(), steam_deck());
	char body[128]; snprintf(body, sizeof body, "%s opens the menu", line);
	overlay_toast_titled(ui_tr("toast.controller"), body, 4.0);
}
/* (UI-02d) while the controller drives the touch screen (the shoulder pair that isn't L and R held: window.c's touch
 * cursor), a badge at the top centre says which panel it is -- the Vita's front touch screen or its rear touch pad --
 * and how to touch; it goes when the pair is let go. RECOMP_OVERLAY_DUMP_UI=touch:front|touch:rear shows it in a dump. */
extern "C" int window_touch_emulation(void);
static int g_force_touch_badge;
static void build_touch_badge(ImDrawList *dl) {
	const int m = g_force_touch_badge ? g_force_touch_badge : g_has_window ? window_touch_emulation() : 0;
	if (m != 1 && m != 2) return;
	const ImVec2 ds = ImGui::GetIO().DisplaySize;
	ImFont *font = ImGui::GetFont(); const float fs = ImGui::GetFontSize() * (ds.x >= 1000 ? 2.0f : 1.0f);
	const PadNames *pn = pad_names_of(pad_family(SDL_HasGamepad() ? player_pad_type() : -1, steam_deck()));
	const char *title = ui_tr(m == 2 ? "touch.badge_rear" : "touch.badge_front");
	char hint[96]; snprintf(hint, sizeof hint, ui_tr("touch.badge_hint"), pn->select);
	const float pad = fs * 0.55f, gap = fs * 0.2f;
	const ImVec2 t1 = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, title), t2 = font->CalcTextSizeA(fs * 0.75f, FLT_MAX, 0.0f, hint);
	const float bw = (t1.x > t2.x ? t1.x : t2.x) + 2 * pad, bh = t1.y + gap + t2.y + 2 * pad;
	const float x = (ds.x - bw) * 0.5f, y = 8 + g_bar_h * g_bar_vis;
	const ImU32 col = m == 2 ? IM_COL32(255, 170, 60, 255) : IM_COL32(80, 200, 255, 255);   /* (the markers' colours: rear orange, front blue) */
	dl->AddRectFilled(ImVec2(x, y), ImVec2(x + bw, y + bh), IM_COL32(16, 18, 24, 200), fs * 0.5f);
	dl->AddRect(ImVec2(x, y), ImVec2(x + bw, y + bh), col, fs * 0.5f, 0, fs * 0.08f > 1.5f ? fs * 0.08f : 1.5f);
	dl->AddText(font, fs, ImVec2(x + (bw - t1.x) * 0.5f, y + pad), col, title);
	dl->AddText(font, fs * 0.75f, ImVec2(x + (bw - t2.x) * 0.5f, y + pad + t1.y + gap), IM_COL32(235, 235, 240, 230), hint);
}
static void build_marks(void) {
	ImDrawList *dl = g_intro ? ImGui::GetForegroundDrawList() : ImGui::GetBackgroundDrawList();   /* over the game's frame (LOAD), under the bar and its menus; over the touch card */
	if (g_full) { if (hud_gamehub_on()) build_hud_gamehub(dl); else build_perf_full(dl); }
	else if (g_nosd) {   /* the overlay: a translucent dark panel at the top-left corner with the lines, as the bitmap version drew it (metrics.c); below the bar while that's down */
		ImFont *font = ImGui::GetFont(); float fs = ImGui::GetFontSize() * 2.0f;   /* the embedded bitmap font at an integer multiple: crisp */
		const float x = 8, y = 8 + g_bar_h * g_bar_vis, pad = 6, lh = fs + 2; float wmax = 0;
		for (int i = 0; i < g_nosd; i++) { ImVec2 sz = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, g_osd[i]); if (sz.x > wmax) wmax = sz.x; }
		/* the full level adds the frame-time graph under the lines: the last ~1.5 s of game frames, one point per
		 * frame, newest at the right; dim guides at 16.7 ms (60 fps) and 33.3 ms (30 fps); the scale is 50 ms, or
		 * the worst frame shown when that is longer, so a stutter stays inside the panel */
		const float gh = g_nft >= 2 ? fs * 3.0f : 0.0f, gw = wmax;
		for (int i = 0; i < g_nosd; i++) hud_text(dl, font, fs, ImVec2(x + pad, y + pad + i * lh), IM_COL32(255, 255, 255, 255), g_osd[i]);
		if (gh > 0) {
			const float gx = x + pad, gy = y + pad + g_nosd * lh + pad;
			float top = 50.0f; for (int i = 0; i < g_nft; i++) if (g_ft[i] > top) top = g_ft[i];
			for (float guide : {1000.0f / 60.0f, 1000.0f / 30.0f}) {
				const float ly = gy + gh - gh * guide / top;
				dl->AddLine(ImVec2(gx, ly), ImVec2(gx + gw, ly), IM_COL32(255, 255, 255, 60), 1.0f);
			}
			ImVec2 pts[240];
			for (int i = 0; i < g_nft; i++) pts[i] = ImVec2(gx + gw * i / (float)(g_nft - 1), gy + gh - gh * g_ft[i] / top);
			dl->AddPolyline(pts, g_nft, IM_COL32(120, 230, 120, 255), ImDrawFlags_None, 1.5f);
		}
	}
	build_osb(dl);   /* (under the touch markers) */
	build_touch_badge(dl);
	if (g_rear[2] > 0) dl->AddRect(ImVec2(g_rear[0], g_rear[1]), ImVec2(g_rear[0] + g_rear[2], g_rear[1] + g_rear[3]), IM_COL32(255, 170, 60, 140), 0.0f, 2.0f);   /* (rounding 0, thickness 2: ImGui 1.92.8+ argument order -- the old (0, 0, 2.0f) put 2 in `flags`, an ImGui user-error assert) */
	for (int i = 0; i < g_nmarks; i++) {
		const OverlayMark &m = g_marks[i];
		ImU32 col = m.rear ? IM_COL32(255, 170, 60, 230) : IM_COL32(80, 200, 255, 230);   /* rear orange, front blue */
		float r = m.cursor ? 14.f : 10.f;
		if (m.pressed) dl->AddCircleFilled(ImVec2(m.x, m.y), r, (col & 0x00ffffff) | IM_COL32(0, 0, 0, 120));
		dl->AddCircle(ImVec2(m.x, m.y), r, col, 0, 2.5f);
		if (m.cursor) { dl->AddLine(ImVec2(m.x - r - 4, m.y), ImVec2(m.x + r + 4, m.y), col, 1.5f); dl->AddLine(ImVec2(m.x, m.y - r - 4), ImVec2(m.x, m.y + r + 4), col, 1.5f); }
	}
}
/* overlay_modal_open: one of our modal dialogs is up (the menu's "Reset all settings…") -- window.c leaves Esc to
 * it so the dialog cancels instead of the whole menu closing (U6) */
int overlay_modal_open(void) {
	return g_modal_open || g_value_edit;
}
/* overlay_dialog_active: the save-data dialog is waiting on the player (the dialog itself is drawn
 * and answered by savedlg_ui.cpp) */
void overlay_input_lost(void) {
	if (!g_ctx) return;
	ImGuiContext *prev = ImGui::GetCurrentContext();
	ImGui::SetCurrentContext(g_ctx);
	savedlg_ui_input_lost();
	ImGui::SetCurrentContext(prev);
}
int overlay_dialog_active(void) {
	if (!g_ctx || !g_has_window) return 0;
	SaveDlgView v; const int k = savedlg_view(&v); savedlg_release();
	if (k == SAVEDLG_LIST || k == SAVEDLG_YESNO) return 1;
	char t[8], x[8]; uint32_t m; int s; return imedlg_view(t, sizeof t, x, sizeof x, &m, &s);   /* (HLE-LIB-05: the IME card) */
}
/* Preload Free Battle: token ketuk launcher -> panel native
 * tampil sejak frame pertama, boot di belakang tanpa pause,
 * Continue ditahan sampai Mulai panel; Mulai -> cover singkat
 * + auto Continue/load slot terpilih; scene12 READY ->
 * apply overlay sekali + counter sekali -> hooks Dojo
 * langsung Homura misi1. MAIN token0: panel/cover tidak
 * pernah. Nirkabel seq tetap membuka panel native sesudah
 * battle/exit seperti v175 (exit = menu Nirkabel asli). */
static void fb_launcher_start_tick(bool force) {
	{ static long long last_token = -1;
	  static double checked = -10;
	  const double now_s = ImGui::GetTime();
	  if (force || now_s - checked >= 0.1) {
		checked = now_s;
		const char *sc = getenv("RECOMP_SENRAN_FREEBATTLE_SHORTCUT");
		const long long token = sc ? atoll(sc) : 0;
		if (token != last_token) {
			last_token = token;
			if (0 && token > 0) { /* v185 shortcut launcher dihapus: token lama diabaikan, Free Battle dari Nirkabel */
				const int gen = fb_shortcut_rearm(
					(int)(token & 0x7fffffff));
				/* Slot save default terbaru dari launcher: env launch
				 * menang, snapshot settings cadangan; panel
				 * native bisa menggantinya sampai Mulai.
				 * -1 = tanpa save: dialog load tidak
				 * dijawab slot lain, Lanjut manual. */
				const char *slot_env = getenv(
					"RECOMP_SENRAN_FREEBATTLE_SAVE_SLOT");
				const int save_slot = slot_env
					? atoi(slot_env)
					: settings_int("freebattle_save_slot", -1);
				fb_set_selected_save_slot(save_slot);
				fprintf(stderr,
				        "freebattle preload: ketuk launcher token=%lld generation=%d cover-opak-sejak-frame-pertama snapshot player=%d enemy=%d stage=bg%d save-slot=%d panel-native-sejak-awal boot-di-belakang-tanpa-pause Continue-ditahan-sampai-Mulai\n",
				        token, gen,
				        settings_int("freebattle_player", 1),
				        settings_int("freebattle_enemy", 15),
				        settings_int("freebattle_stage", 12),
				        fb_selected_save_slot());
				/* Panel native sejak awal, guest tidak dipause:
				 * g_open hanya merutekan input ke panel +
				 * menggambarnya; apply_pause mengecualikan
				 * preload. Intro/prep/layout/quit ditutup tick
				 * di bawah supaya tidak menimpa panel. */
				g_fb_panel_open = true;
				g_fb_from_wireless = false;
				g_fb_from_shortcut = true;
				g_fb_preload = true;
				g_fb_mode_ui = true;
				g_intro = false; g_paused = false;
				g_quit_card = false;
				/* Panel preload sendiri UI sentuh pertama:
				 * kartu intro first-run tidak boleh muncul
				 * mempause battle sesudah cover lepas. */
				if (!settings_has("touch_intro_shown")) {
					settings_set_int("touch_intro_shown", 1);
					save_settings();
				}
				g_open = true; apply_pause();
				fb_log_save_source("preload-panel");
			} else {
				if (fb_shortcut_state() == FB_SHORTCUT_ARMED ||
				    fb_shortcut_state() == FB_SHORTCUT_READY ||
				    fb_cover_visible() || fb_preload_choosing())
					fb_shortcut_cancel_all();
				if (g_fb_preload) {
					g_fb_preload = false; g_fb_from_shortcut = false;
					g_fb_mode_ui = false; g_open = false;
					apply_pause();
				}
				fprintf(stderr,
				        "freebattle v185: shortcut/preload launcher dihapus, MAIN biasa tanpa skip/cover, Free Battle dari Nirkabel\n");
			}
		}
	  } }
	if (fb_cover_visible() && (g_open || g_intro || g_paused ||
	                           g_prep_card || g_layout_card ||
	                           g_quit_card || g_fb_mode_ui)) {
		/* v182 menu/intro/prep/layout/quit/panel tidak boleh
		 * membuka celah di cover atau mempause boot di
		 * belakangnya (prep di-skip seperti tombol Skip-nya,
		 * layout dijawab default touch seperti Escape). */
		if (g_prep_card) { g_prep_card = false; gfx_gpu_shader_prep_skip(); }
		if (g_layout_card) { g_layout_card = false; g_layout_ask = 0; g_layout_answer = 1; }
		g_open = false; g_intro = false; g_paused = false;
		g_quit_card = false; g_fb_mode_ui = false; g_fb_preload = false;
		apply_pause();
		fprintf(stderr,
		        "freebattle cover: menu/intro/prep/layout/quit ditutup selama cover generation=%d\n",
		        fb_shortcut_generation());
	}
	if (fb_preload_choosing() &&
	    (g_intro || g_paused || g_prep_card || g_layout_card ||
	     g_quit_card || !g_open || !g_fb_mode_ui)) {
		/* Selama memilih: intro/prep/layout/quit tidak menimpa
		 * panel dan tidak mempause boot; panel preload dipasang
		 * lagi bila ada jalur yang menutupnya tanpa Mulai/
		 * Kembali (keputusan pengguna hanya dua tombol itu). */
		if (g_prep_card) { g_prep_card = false; gfx_gpu_shader_prep_skip(); }
		if (g_layout_card) { g_layout_card = false; g_layout_ask = 0; g_layout_answer = 1; }
		g_intro = false; g_paused = false; g_quit_card = false;
		g_fb_panel_open = true; g_fb_preload = true;
		g_fb_from_shortcut = true; g_fb_mode_ui = true;
		g_open = true; apply_pause();
	}
	if (fb_shortcut_state() == FB_SHORTCUT_READY &&
	    !fb_preload_choosing() && fb_start_take_apply()) {
		fb_shortcut_take_panel_open();   /* READY -> DONE sekali */
		const int player = settings_int("freebattle_player", 1);
		const int enemy = settings_int("freebattle_enemy", 15);
		const int stage = settings_int("freebattle_stage", 12);
		const bool isolate =
			settings_int("freebattle_isolate_ingame", 1) != 0;
		char status[512] = "";
		bool ok = fb_char_ok(player) && fb_char_ok(enemy) &&
		          fb_stage_ok(stage) &&
		          settings_int("freebattle_active", 1) &&
		          !fb_session_pending_off();
		if (ok)
			ok = freebattle_apply_ui(player, enemy, stage,
			                         isolate, status,
			                         sizeof status);
		FbConfig cur; fb_current(fb_fs_root(), &cur);
		if (ok && cur.enabled && cur.player == player &&
		    cur.enemy == enemy && cur.stage == stage) {
			const int counter =
				settings_int("freebattle_cpu_counter", 0) + 1;
			char cv[16]; snprintf(cv, sizeof cv, "%d", counter);
			settings_set_own("freebattle_cpu_counter", cv);
			settings_set_own("freebattle_cpu_start", "1");
			save_settings();
			fprintf(stderr,
			        "freebattle cover: scene12 Dojo siap apply-overlay-sekali + counter=%d sekali player=%s enemy=%s stage=bg%d load-verified=%d, langsung Homura misi1\\n",
			        counter, fb_char_names[player],
			        fb_char_names[enemy], stage,
			        fb_load_verified());
			fb_log_save_source("scene12-apply-once");
		} else {
			fprintf(stderr,
			        "freebattle cover: scene12 apply GAGAL player=%d enemy=%d stage=%d active=%d status=%s, cover Lanjut manual (panel Nirkabel tetap ada)\\n",
			        player, enemy, stage,
			        settings_int("freebattle_active", 1), status);
			fb_start_apply_failed();
		}
	}
	static int fb_lobby_seen = -1;
	const int seq = repatch_net_lobby_seq();
	if (fb_lobby_seen < 0) fb_lobby_seen = seq;
	else if (seq != fb_lobby_seen) {
		fb_lobby_seen = seq;
		if (fb_cover_visible() || fb_preload_choosing()) {
			fprintf(stderr,
			        "freebattle cover: wireless seq=%d di belakang cover/panel preload diabaikan (start launcher jalan)\\n",
			        seq);
		} else if (!settings_int("freebattle_active", 1) ||
		           fb_session_pending_off()) {
			fprintf(stderr,
			        "freebattle mode: wireless menu selected seq=%d, Free Battle OFF langsung, menu Nirkabel asli tanpa panel (v175)\\n",
			        seq);
		} else {
			g_fb_panel_open = true; g_fb_from_wireless = true;
			g_fb_from_shortcut = false; g_fb_preload = false;
			g_fb_mode_ui = true;
			fprintf(stderr,
			        "freebattle mode: wireless menu selected seq=%d, UI mode Free Battle sendiri dibuka, bukan setting (v151 prepare-path)\\n",
			        seq);
			overlay_open();
		}
	}
}
/* everything the closed state shows, and the bar's state machine (see the file's header comment) */
static void build_closed(void) {
	ImGuiIO &io = ImGui::GetIO();
	const float w = io.DisplaySize.x, hgt = io.DisplaySize.y, dt = io.DeltaTime;
	const double t = ImGui::GetTime();
	g_bar_h = 0;
	const bool popup_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
	if (g_dismiss_req) {   /* Escape: the menus close, the bar leaves, and the pointer sitting in the top zone doesn't bring it straight back */
		g_dismiss_req = false;
		if (popup_open) ImGui::ClosePopupsExceptModals();
		g_bar_want = false; g_bar_pin_until = -1e9; g_bar_active_t = -1e9; g_hot_since = -1; g_hot_block = true;
	}
	if (g_has_window) fb_launcher_start_tick();   /* v181 token/cover/apply */
	if (fb_cover_visible()) { build_fb_cover(w, hgt); return; }
	if (g_has_window) {
		pad_hint_maybe(t);   /* (HINT-01) */
		if (!g_toast_checked) {   /* the hint, once per game, on this overlay's first windowed frame */
			g_toast_checked = true;
			if (!settings_has("touch_intro_shown")) {   /* the player's first game: the touch card first (it says where the menu is too) */
				g_intro = true; g_paused = true; apply_pause();   /* (HINT-01: the start hint still comes once, at the next start -- it was marked shown here, and never came) */
			} else if (!settings_has("menu_hint_shown")) { g_toast_until = t + TOAST_S; menu_hint_toast(); settings_set_int("menu_hint_shown", 1); save_settings(); }
		}
		const ImVec2 m = io.MousePos;
		const bool inside = ImGui::IsMousePosValid(&m) && m.x >= 0 && m.x < w && m.y >= 0 && m.y < hgt;   /* (focused but outside the window, e.g. on the title bar: the backend reports a position there too) */
		const float bar_h = ImGui::GetFrameHeight();
		const bool in_hot = inside && m.y <= HOT_PX;
		if (!in_hot) { g_hot_since = -1; g_hot_block = false; }
		else if (g_hot_since < 0) g_hot_since = t;
		/* (BAR-NOHOVER 2026-11-13, owner: the menu only through F10 or the pad combination) the pointer resting at the top
		 * edge no longer brings the bar down, and the pull tab is gone: the full menu (F10, Select + Start, PS) has it all */
		const bool over_bar = inside && g_bar_vis > 0 && m.y <= bar_h * g_bar_vis + 2;
		if (over_bar || popup_open || io.WantCaptureMouse || t < g_bar_pin_until) g_bar_active_t = t;
		if (g_bar_want && t - g_bar_active_t > HIDE_S) g_bar_want = false;
		const float tab_target = 0.0f;   /* (BAR-NOHOVER: no pull tab) */
		g_tab_a += (tab_target - g_tab_a) * (dt > 0.1f ? 1.0f : dt * 8.0f);
		if ((tab_target == 0.0f && g_tab_a < 0.02f) || g_bar_vis > 0.01f) g_tab_a = 0;   /* (gone at once as the bar arrives: the two never overlap) */
		/* the OS cursor: hidden after a few seconds still over the picture, back the moment it moves */
		const bool moved = m.x != g_last_mouse.x || m.y != g_last_mouse.y; g_last_mouse = m;
		if (moved || ImGui::IsAnyMouseDown()) g_idle_since = t;
		if (g_bar_vis <= 0 && !popup_open && !io.WantCaptureMouse && !g_paused && t - g_idle_since > CURSOR_HIDE_S) ImGui::SetMouseCursor(ImGuiMouseCursor_None);
		if (g_touch_cursor && g_bar_vis <= 0 && !popup_open && !io.WantCaptureMouse) ImGui::SetMouseCursor(ImGuiMouseCursor_None);   /* (the touch mark stands in for it) */
	} else {   /* headless (the dump): no pointer; RECOMP_OVERLAY_DUMP_UI says what to show */
		if (g_force_bar) { g_bar_vis = 1; g_bar_want = true; }
		if (g_force_toast) { g_toast_until = t + TOAST_S; g_force_toast = false; menu_hint_toast(); overlay_toast_titled("Balance", "[A] [D] tilt left / right", TOAST_S); }
	}
	{	/* the slide, at a fixed rate either way */
		const float target = g_bar_want ? 1.0f : 0.0f, step = dt > 0.1f ? 1.0f : dt / SLIDE_S;
		g_bar_vis += target > g_bar_vis ? fminf(step, target - g_bar_vis) : -fminf(step, g_bar_vis - target);
	}
	/* v147 mode Nirkabel CPU sendiri (Nelliel): masuk Nirkabel Lokal
	 * skip pemeriksaan jaringan/adhoc, langsung membuka pemilihan
	 * CPU/Free Battle (pemain/musuh CPU/tempat/full max). Terapkan
	 * dari sini = langsung battle 1vs1 arena pilihan, tanpa trigger
	 * misi/Girl's Heart Homura. Menggantikan toast v146. */
	if (g_has_window) {
		/* v175 finalisasi pending-OFF sesudah exit/pause-abort. */
		if (!fb_session_active() &&
		    (fb_session_pending_off() || settings_int("freebattle_pending_off", 0))) {
			char err[256] = "";
			if (!fb_disable(fb_fs_root(), err, sizeof err)) {
				fb_session_take_pending_off();
				settings_set_own("freebattle_pending_off", "0");
				settings_set_own("freebattle_active", "0");
				settings_set_own("freebattle_fullmax", "0");
				save_settings();
				fprintf(stderr, "freebattle ui: pending OFF difinalkan sesudah keluar battle (.off written, intercept mati, dynamic serve original; v175)\n");
			} else {
				fprintf(stderr, "freebattle ui: pending OFF finalisasi FAILED: %s\n", err);
			}
		}
	}
	if (g_has_window) {   /* the shader prep (gfx_gpu.c): the card when it asks (after the touch card), the corner line while skipped, a toast when done */
		int done, total; double eta; const int ps = gfx_gpu_shader_prep(&done, &total, &eta);
		if (g_layout_ask && !g_layout_card && !g_intro && !g_open) { g_layout_card = true; g_open = true; apply_pause(); }   /* (the game waits for it: before the prep card) */
		else if (ps == 1 && !g_intro && !g_open && !g_layout_card) { g_prep_card = true; g_open = true; apply_pause(); }
		else if (ps == 2 && total > 0) build_prep_corner(w, hgt, done, total);
		else if (ps == 3) overlay_toast_titled(ui_tr("toast.shaders_ready"), ui_tr("toast.shaders_body"), 4.0);
	}
	if (g_bar_vis > 0) build_bar(w);
	if (g_tab_a > 0) build_tab(w, t);
	if (g_intro) build_intro();   /* (the touch card in place of the pause banner; the markers drawn over it) */
	build_marks();
	if (g_has_window) savedlg_ui_build(w, hgt);
	if (g_has_window) imedlg_ui_build(w, hgt);   /* (HLE-LIB-05) */
	if (g_paused && !g_intro) build_pause_banner(w, hgt);
	toasts_take(t);
	if (g_ntoasts) build_toasts(w, hgt, t);
}

/* shared by overlay_frame, overlay_marks and overlay_render_forced: builds one ImGui frame and renders
 * it into `target` with LOAD (never CLEAR -- the game's own frame, or the dump path's copy of it, is
 * already there and must show through everywhere the overlay doesn't draw). `have_window` picks
 * whether the SDL3 platform backend supplies DisplaySize/DeltaTime/mouse (interactive) or this
 * function sets them itself from the caller's w/h/dt_s (headless: see this file's own header
 * comment on the render paths). A frame that drew nothing (the bar away, no HUD) costs no render pass. */
static ImDrawData *build_prepare_frame(SDL_GPUCommandBuffer *cmd, uint32_t w, uint32_t h, double dt_s, bool have_window, void (*build)(void) = build_ui) {
	if (!g_ctx || !w || !h) return nullptr;
	ImGui::SetCurrentContext(g_ctx);
	ImGuiIO &io = ImGui::GetIO();
	/* keyboard and gamepad navigation only while the full menu is up: the bar is pointer-only, and while
	 * it's closed a game's keys and pad are the game's (window.c forwards only mouse events then) */
	io.ConfigFlags &= ~(ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad);
	if (g_open) io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
	ImGui_ImplSDLGPU3_NewFrame();
	if (have_window) {
		ImGui_ImplSDL3_NewFrame();
		savedlg_ui_gamepad_frame(SDL_HasGamepad() || window_osb_shown());   /* (U12c) after the backend cleared the flag: a pad keeps it -- and (SAVEDLG-TOUCH) the on-screen buttons while they show: on a tablet with no pad the backend clears it every frame, and ImGui then wiped the keys they press */
	} else {
		io.DisplaySize = ImVec2((float)w, (float)h);
		io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
		io.DeltaTime = dt_s > 0 ? (float)dt_s : 1.0f / 60.0f;
	}
	{	/* the scale for this window (ui_scale.h): from the base style each time it changes, before NewFrame lays out
		 * anything; sizes in the code are in em (GetFontSize), so they follow the font */
		const float dpi = have_window && g_window ? SDL_GetDisplayContentScale(SDL_GetDisplayForWindow(g_window)) : 1.0f;
		const float k = overlay_ui_scale(io.DisplaySize.y, dpi);
		if (std::fabs(k - g_ui_scale) > 0.005f) {
			ImGuiStyle &st = ImGui::GetStyle();
			st = g_base_style; st.ScaleAllSizes(k); st.FontSizeBase = g_base_style.FontSizeBase * k;   /* (not FontScaleDpi: PushFont(nullptr, em * x) passes sizes already in em, which FontScaleDpi would scale a second time) */
			g_ui_scale = k;
		}
	}
	ImGui::NewFrame();
	g_mouse_captured = io.WantCaptureMouse;   /* (computed by NewFrame from where the pointer was: the bar, a menu, the tab) */
	build();
	ImGui::Render();
	ImDrawData *dd = ImGui::GetDrawData();
	if (g_skip_draw || dd->DisplaySize.x <= 0 || dd->DisplaySize.y <= 0 || dd->TotalVtxCount == 0) return nullptr;
	/* RECOMP_OVERLAY_DEBUG=1: what ImGui handed the backend this frame -- per draw command, the vertices it
	 * indexes: their position box, how many are not finite, the first one's colour (a verification aid
	 * for the headless dump, where the picture can't be watched being drawn) */
	static int dbg = -1; if (dbg < 0) dbg = std::getenv("RECOMP_OVERLAY_DEBUG") != nullptr;
	if (dbg) {
		std::fprintf(stderr, "    overlay frame: %d lists, %d vtx, %d idx\n", dd->CmdListsCount, dd->TotalVtxCount, dd->TotalIdxCount);
		for (int l = 0; l < dd->CmdListsCount; l++) {
			const ImDrawList *dl = dd->CmdLists[l];
			for (int c = 0; c < dl->CmdBuffer.Size; c++) {
				const ImDrawCmd &pc = dl->CmdBuffer[c];
				if (!pc.ElemCount) continue;
				float x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX; int bad = 0;
				for (unsigned i = 0; i < pc.ElemCount; i++) {
					const ImDrawVert &v = dl->VtxBuffer[dl->IdxBuffer[pc.IdxOffset + i] + pc.VtxOffset];
					if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.uv.x) || !std::isfinite(v.uv.y)) { bad++; continue; }
					x0 = fminf(x0, v.pos.x); y0 = fminf(y0, v.pos.y); x1 = fmaxf(x1, v.pos.x); y1 = fmaxf(y1, v.pos.y);
				}
				const ImDrawVert &v0 = dl->VtxBuffer[dl->IdxBuffer[pc.IdxOffset] + pc.VtxOffset];
				std::fprintf(stderr, "      list %d '%s' cmd %d: %u idx (vtx off %u, idx off %u) clip (%.0f,%.0f)-(%.0f,%.0f) pos box (%.1f,%.1f)-(%.1f,%.1f) nonfinite %d first col %08x uv (%.4f,%.4f) texdata %p (status %d, %dx%d)\n",
					l, dl->_OwnerName ? dl->_OwnerName : "?", c, pc.ElemCount, pc.VtxOffset, pc.IdxOffset, pc.ClipRect.x, pc.ClipRect.y, pc.ClipRect.z, pc.ClipRect.w, x0, y0, x1, y1, bad, v0.col, v0.uv.x, v0.uv.y,
					(void *)pc.TexRef._TexData, pc.TexRef._TexData ? (int)pc.TexRef._TexData->Status : -1, pc.TexRef._TexData ? pc.TexRef._TexData->Width : 0, pc.TexRef._TexData ? pc.TexRef._TexData->Height : 0);
			}
		}
	}
	/* mandatory before the render pass below: uploads the vertex/index buffers. It also acquires and
	 * submits a command buffer of its own whenever ImGui has a texture to create or update (the font
	 * atlas: the first frame, and any frame a new glyph is rasterised), with SDL's plain
	 * SDL_SubmitGPUCommandBuffer -- the backend is third_party code built without gpulock.h's renames
	 * -- so the whole call runs under the host's submit lock, as every submit must (gpulock.h) */
	gpu_lock(); ImGui_ImplSDLGPU3_PrepareDrawData(dd, cmd); gpu_unlock();
	return dd;
}
static ImDrawData *g_prepared_dd = nullptr;
static void render_frame(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, uint32_t w, uint32_t h, double dt_s, bool have_window, void (*build)(void) = build_ui) {
	ImDrawData *dd = build_prepare_frame(cmd, w, h, dt_s, have_window, build);
	if (!dd) return;
	SDL_GPUColorTargetInfo ti = {};
	ti.texture = target; ti.load_op = SDL_GPU_LOADOP_LOAD; ti.store_op = SDL_GPU_STOREOP_STORE; ti.cycle = false;
	SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &ti, 1, nullptr);
	ImGui_ImplSDLGPU3_RenderDrawData(dd, cmd, rp);
	SDL_EndGPURenderPass(rp);
}
void overlay_draw_prepared(SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *rp) {
	if (!g_prepared_dd || !rp) return;
	ImGui_ImplSDLGPU3_RenderDrawData(g_prepared_dd, cmd, rp);
	g_prepared_dd = nullptr;
}
void overlay_draw_prepared_pass(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target) {
	if (!g_prepared_dd || !target) { g_prepared_dd = nullptr; return; }
	SDL_GPUColorTargetInfo ti = {};
	ti.texture = target; ti.load_op = SDL_GPU_LOADOP_LOAD; ti.store_op = SDL_GPU_STOREOP_STORE; ti.cycle = false;
	SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &ti, 1, nullptr);
	overlay_draw_prepared(cmd, rp);
	SDL_EndGPURenderPass(rp);
}
/* ---- the touch card (this file's header): the three ways to touch, the device last used highlighted */
enum { DEV_KBM, DEV_PAD, DEV_TOUCH };
static int g_intro_dev = -1; static double g_intro_done = -1;   /* the device highlighted (-1: not yet chosen); when the touch was made */
static double g_intro_since = -1;   /* (INTRO-01) when the card first showed: it ends by itself after INTRO_SKIP_S */
static double g_intro_at = -1;   /* headless (RECOMP_OVERLAY_DUMP_UI=intro@<seconds>): the moment of the loops drawn */
extern "C" int window_touch_contacts(int port, int *keys, int *xs, int *ys, int max);
/* the card's input icons: Kenney's Input Prompts (CC0), third_party/kenney-prompts/make.py's ICONS in this order, white
 * masks the card tints. Each pad family has seven from P_PAD: the left and right bumpers held and up, the south button
 * pressed and up, the left stick */
enum { P_OPTION, P_OPTION_UP, P_ALT, P_ALT_UP, P_MOUSE, P_MOUSE_LEFT, P_MOUSE_RIGHT, P_FINGER, P_PAD, P_N = P_PAD + 3 * 7 };
enum { PAD_L, PAD_L_UP, PAD_R, PAD_R_UP, PAD_A, PAD_A_UP, PAD_STICK };
enum { FAM_PS, FAM_XBOX, FAM_SWITCH };
static const int P_COLS = 8;
static ImFontAtlasRectId g_prompts[3] = {ImFontAtlasRectId_Invalid, ImFontAtlasRectId_Invalid, ImFontAtlasRectId_Invalid};   /* 128, 64 and 32 pixels a cell */
static void prompts_load(void) {   /* once, in a frame: the masks into ImGui's own font texture, which every path already draws from */
	static bool tried; if (tried) return; tried = true;
	int w, h, n; unsigned char *px = stbi_load_from_memory(prompts_png, (int)sizeof prompts_png, &w, &h, &n, 1);
	if (!px) return;
	ImFontAtlas *atlas = ImGui::GetIO().Fonts;
	for (int l = 0; l < 3; l++) {
		if (l) {   /* each level half the one before, a pixel the mean of four (in place: a write never passes a read) */
			for (int y = 0; y < h / 2; y++) for (int x = 0; x < w / 2; x++) { const unsigned char *s = px + 2 * y * w + 2 * x; px[y * (w / 2) + x] = (unsigned char)((s[0] + s[1] + s[w] + s[w + 1] + 2) / 4); }
			w /= 2; h /= 2;
		}
		ImFontAtlasRect r; g_prompts[l] = atlas->AddCustomRect(w, h, &r);   /* (queues its upload: the pixels are written before the frame renders) */
		if (g_prompts[l] == ImFontAtlasRectId_Invalid) break;
		ImTextureData *tex = atlas->TexData;   /* (after the add: it may have grown the texture) */
		ImFontAtlasTextureBlockConvert(px, ImTextureFormat_Alpha8, w, (unsigned char *)tex->GetPixelsAt(r.x, r.y), tex->Format, tex->GetPitch(), w, h);
	}
	stbi_image_free(px);
}
static void prompt(ImDrawList *dl, int k, ImVec2 c, float size, ImU32 col) {   /* icon k, size across, centred on c */
	const float fb = ImGui::GetIO().DisplayFramebufferScale.y, px = size * fb;
	int l = px > 70 ? 0 : px > 35 ? 1 : 2;   /* the smallest level about as big as the size drawn: drawn down, sharp, never up */
	while (l > 0 && g_prompts[l] == ImFontAtlasRectId_Invalid) l--;
	ImFontAtlas *atlas = ImGui::GetIO().Fonts; ImFontAtlasRect r;
	if (g_prompts[l] == ImFontAtlasRectId_Invalid || !atlas->GetCustomRect(g_prompts[l], &r)) return;
	const int rows = (P_N + P_COLS - 1) / P_COLS;
	const ImVec2 d((r.uv1.x - r.uv0.x) / P_COLS, (r.uv1.y - r.uv0.y) / rows), uv(r.uv0.x + k % P_COLS * d.x, r.uv0.y + k / P_COLS * d.y);
	const ImVec2 p(roundf((c.x - size * 0.5f) * fb) / fb, roundf((c.y - size * 0.5f) * fb) / fb);   /* (on whole pixels: sharp) */
	dl->AddImage(atlas->TexRef, p, ImVec2(p.x + size, p.y + size), uv, ImVec2(uv.x + d.x, uv.y + d.y), col);
}
static void pad_names(const char **l, const char **r, const char **a, bool *touchpad, int *fam) {   /* the first pad's own button names and icons */
	*l = "L1"; *r = "R1"; *a = "Cross"; *touchpad = true; *fam = FAM_PS;   /* (the Vita's own names, and a DualShock 4's or DualSense's: unless the pad says otherwise) */
	int n = 0; SDL_JoystickID *ids = SDL_GetGamepads(&n);
	if (ids && n > 0) {
		const SDL_GamepadType t = SDL_GetGamepadTypeForID(ids[0]);
		if (t == SDL_GAMEPAD_TYPE_XBOX360 || t == SDL_GAMEPAD_TYPE_XBOXONE) { *l = "LB"; *r = "RB"; *a = "A"; *touchpad = false; *fam = FAM_XBOX; }
		else if (t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR) { *l = "L"; *r = "R"; *a = "B"; *touchpad = false; *fam = FAM_SWITCH; }
		else if (t == SDL_GAMEPAD_TYPE_PS3) *touchpad = false;
	}
	SDL_free(ids);
}
static float ease(float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
/* one device's demonstration at p (its top-left), w x h: its buttons doing the touch, beside a small Vita screen whose
 * marker is the one play draws (build_marks: front blue, rear orange). Played on a loop for the highlighted device,
 * the others at rest with their buttons down; the keyboard's and the pad's loops alternate the front and the rear */
static void intro_demo(ImDrawList *dl, int dev, bool on, int fam, ImVec2 p, float w, float h, double t) {
	const float em = ImGui::GetFontSize(), H = h * 0.74f, sw = h * 1.12f, sh = sw * 544 / 960;
	const ImVec2 s0(p.x + w - sw, p.y + (h - sh) * 0.5f - em * 0.35f), s1(s0.x + sw, s0.y + sh);   /* the screen; its caption below */
	const ImU32 idle = on ? ui::u32(ui::text, 0.92f) : ui::u32(ui::muted, 0.7f), lit = on ? ui::u32(ui::accent) : ui::u32(ui::text, 0.6f);
	const float cy = (s0.y + s1.y) * 0.5f, step = H * 0.8f;   /* the icons' centre line, the screen's; their spacing (cells have margins) */
	const double period = dev == DEV_PAD ? 3.6 : dev == DEV_KBM ? 3.0 : 2.0;
	const float u = on ? (float)fmod(t, period) : dev == DEV_PAD ? 2.1f : dev == DEV_KBM ? 1.3f : 0.7f;   /* (at rest: the moment the touch lands) */
	const bool rear = on && dev != DEV_TOUCH && ((long)(t / period) & 1);
	dl->AddRectFilled(s0, s1, ui::u32(ui::bg, 0.85f), em * 0.25f);
	dl->AddRect(s0, s1, on ? ui::u32(ui::text, 0.35f) : ui::u32(ui::muted, 0.3f), em * 0.25f, 0, 1.0f);
	if (dev != DEV_TOUCH) {
		const char *cap = rear ? "rear" : "front"; const float fs = em * 0.78f;
		const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, cap);
		dl->AddText(ImGui::GetFont(), fs, ImVec2((s0.x + s1.x - ts.x) * 0.5f, s1.y + em * 0.15f), ui::u32(ui::muted, on ? 1.0f : 0.7f), cap);
	}
	ImVec2 m(s0.x + sw * 0.62f, s0.y + sh * 0.45f); bool shown = false, pressed = false, cursor = false; float since = -1;   /* the marker; seconds since it pressed */
	const float ex = s0.x - H * 0.3f;   /* where the icons end */
	if (dev == DEV_KBM) {
#ifdef __APPLE__
		const int key = P_OPTION;
#else
		const int key = P_ALT;
#endif
		const bool held = u >= 0.35f && u < 2.5f, click = held && u >= 1.2f && u < 1.55f;
		const ImVec2 kc(ex - step - H * 0.5f, cy + (held ? H * 0.03f : 0)), mc(ex - H * 0.5f, cy);
		prompt(dl, held ? key : key + 1, kc, H, held ? lit : idle);
		prompt(dl, P_MOUSE, mc, H, idle);
		if (click) prompt(dl, rear ? P_MOUSE_RIGHT : P_MOUSE_LEFT, mc, H, lit);
		if (held) { shown = true; const float k = ease((u - 0.35f) / 0.75f); m = ImVec2(s0.x + sw * (0.3f + 0.32f * k), s0.y + sh * (0.62f - 0.17f * k)); }
		pressed = click; since = u >= 1.2f && held ? u - 1.2f : -1;
	} else if (dev == DEV_PAD) {
		const int base = P_PAD + fam * 7;
		const bool held = u >= 0.3f && u < 3.0f, press = held && u >= 2.0f && u < 2.35f;
		const float mv = u >= 0.7f && u < 1.7f ? sinf((u - 0.7f) * 3.14159f) : 0;   /* the stick pushed, up and to the right, and let go */
		const ImVec2 bc(ex - 2 * step - H * 0.5f, cy + (held ? H * 0.03f : 0)), sc(ex - step - H * 0.5f + mv * H * 0.07f, cy - mv * H * 0.04f), ac(ex - H * 0.5f, cy);
		prompt(dl, base + (rear ? (held ? PAD_R : PAD_R_UP) : (held ? PAD_L : PAD_L_UP)), bc, H, held ? lit : idle);
		prompt(dl, base + PAD_STICK, sc, H, idle);
		prompt(dl, base + (press ? PAD_A : PAD_A_UP), ac, press ? H * 0.92f : H, press ? lit : idle);
		if (held) { shown = cursor = true; const float k = ease((u - 0.7f) / 1.0f); m = ImVec2(s0.x + sw * (0.5f + 0.14f * k), s0.y + sh * (0.5f - 0.08f * k)); }
		pressed = press; since = held && u >= 2.0f ? u - 2.0f : -1;
	} else {   /* a finger over the screen, coming down onto it */
		const float down = u < 0.6f ? ease(u / 0.6f) : u < 0.95f ? 1 : 1 - ease((u - 0.95f) / 0.4f);
		pressed = u >= 0.6f && u < 0.95f; shown = pressed; since = u >= 0.6f ? u - 0.6f : -1;
		const float fh = H * 1.45f * (1.12f - 0.12f * down);   /* (the finger's icon is small in its cell; it shrinks as it comes down) */
		prompt(dl, P_FINGER, ImVec2(m.x + fh * 0.02f, m.y + fh * 0.07f + (1 - down) * H * 0.18f), fh, idle);   /* (the fingertip sits at 0.48, 0.43 of the cell) */
	}
	const ImU32 mc = rear ? IM_COL32(255, 170, 60, 230) : IM_COL32(80, 200, 255, 230);
	const float r = sh * (cursor ? 0.15f : 0.11f);
	if (on && since >= 0 && since < 0.6f) dl->AddCircle(m, r * (1 + since * 3.0f), (mc & 0x00ffffff) | ((ImU32)(200 * (1 - since / 0.6f)) << 24), 0, 1.5f);   /* the touch's ripple */
	if (shown) {
		if (pressed) dl->AddCircleFilled(m, r, (mc & 0x00ffffff) | IM_COL32(0, 0, 0, 120));
		dl->AddCircle(m, r, mc, 0, 1.6f);
		if (cursor) { dl->AddLine(ImVec2(m.x - r * 1.5f, m.y), ImVec2(m.x + r * 1.5f, m.y), mc, 1.0f); dl->AddLine(ImVec2(m.x, m.y - r * 1.5f), ImVec2(m.x, m.y + r * 1.5f), mc, 1.0f); }
	}
}
static void build_intro(void) {
	const double t = g_intro_at >= 0 ? g_intro_at : ImGui::GetTime();
	prompts_load();
	if (g_has_window && (g_intro_dev < 0 || g_intro_done < 0))
#ifdef __ANDROID__
		g_intro_dev = SDL_HasGamepad() ? DEV_PAD : DEV_TOUCH;
#else
		g_intro_dev = window_kbm_active() ? DEV_KBM : DEV_PAD;   /* (the device last used, as play sees it; headless, the one asked for) */
#endif
	if (g_intro_done < 0 && g_has_window) {   /* a real touch on either panel, through the in-game path: done (its input says which device) */
		int keys[8], xs[8], ys[8];
		for (int port = 0; port < 2 && g_intro_done < 0; port++) {
			const int n = window_touch_contacts(port, keys, xs, ys, 8);
			if (n > 0) { const int k = keys[0]; g_intro_dev = k == 1 ? DEV_KBM : k >= 20 ? DEV_TOUCH : (k >= 4 && k <= 6) ? (window_kbm_active() ? DEV_KBM : DEV_PAD) : DEV_PAD; g_intro_done = t; }
		}
	} else if (g_has_window && g_intro_done >= 0 && t - g_intro_done > 1.2) intro_end();   /* (a moment to see it worked, then the game) */
	if (g_has_window && g_intro_at < 0) {   /* (INTRO-01) untouched: it ends by itself */
		if (g_intro_since < 0) g_intro_since = t;
		if (g_intro_done < 0 && intro_timed_out(g_intro_since, t)) { intro_end(); return; }
	}
	const double left = g_intro_since >= 0 ? INTRO_SKIP_S - (t - g_intro_since) : INTRO_SKIP_S;
	const char *pl, *pr, *pa; bool tp; int fam; pad_names(&pl, &pr, &pa, &tp, &fam);
#ifdef __APPLE__
	const char *alt = "Option";
#else
	const char *alt = "Alt";
#endif
	char kbm[200], padb[240];
	snprintf(kbm, sizeof kbm, "Hold %s and click to touch the screen. Right-click instead to touch the rear pad.", alt);
	snprintf(padb, sizeof padb, "Hold %s and steer the cursor with a stick, then press %s to touch. %s does the same on the rear pad.%s", pl, pa, pr, tp ? " The touchpad works too." : "");
	const struct { const char *name, *how; } devs[3] = {{"With keyboard and mouse", kbm}, {"With a controller", padb}, {"On a touch screen", "Touch the picture, as you would the Vita's own screen."}};   /* (INTRO-01: "With ..." -- three ways to touch, not a choice of what to play with) */
	const ImGuiViewport *vp = ImGui::GetMainViewport(); const float em = ImGui::GetFontSize();
	ImGui::GetBackgroundDrawList()->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y), ui::u32(ui::bg, 0.55f));   /* (the paused game, dimmed behind it) */
	const float cw = fminf(vp->Size.x - 2 * em, 38 * em);
	ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSizeConstraints(ImVec2(cw, 0), ImVec2(cw, vp->Size.y - 2 * em));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 1.4f, em * 1.2f));
	ImGui::Begin("##touchcard", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs);   /* (a click anywhere, the card too, is a touch) */
	ui::heading(g_intro_done < 0 ? "How to touch the screen" : "That's it", em * 1.35f);
	ui::muted_wrapped("Vita games are played with the touch screen as well as buttons. Here's how to touch it:");
	ImGui::Dummy(ImVec2(0, em * 0.2f));
	const float dh = em * 3.8f, dw = dh * 3.3f;   /* each row's demonstration strip (intro_demo), at its right */
	for (int d =
#ifdef __ANDROID__
		1   /* (v12: no keyboard-and-mouse row on the phone) */
#else
		0
#endif
		; d < 3; d++) {
		const bool on = d == g_intro_dev;
		ImGui::PushStyleColor(ImGuiCol_ChildBg, on ? ui::with_alpha(ui::accent, 0.13f) : ui::card);
		ImGui::PushStyleColor(ImGuiCol_Border, on ? ui::with_alpha(ui::accent, 0.55f) : ui::border);
		ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, em * 0.4f);
		char id[16]; snprintf(id, sizeof id, "##dev%d", d);
		ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders);
		const ImVec2 at = ImGui::GetCursorScreenPos(); const float avail = ImGui::GetContentRegionAvail().x;
		ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + avail - dw - em);
		ImGui::BeginGroup();
		ImGui::PushStyleColor(ImGuiCol_Text, on ? ui::accent : ui::text); ImGui::TextUnformatted(devs[d].name); ImGui::PopStyleColor();
		ImGui::PushStyleColor(ImGuiCol_Text, on ? ui::text : ui::muted); ImGui::TextWrapped("%s", devs[d].how); ImGui::PopStyleColor();
		ImGui::EndGroup(); ImGui::PopTextWrapPos();
		const float th = ImGui::GetItemRectSize().y;
		if (th < dh) ImGui::Dummy(ImVec2(0, fmaxf(0, dh - th - ImGui::GetStyle().ItemSpacing.y)));
		intro_demo(ImGui::GetWindowDrawList(), d, on, fam, ImVec2(at.x + avail - dw, at.y + (fmaxf(th, dh) - dh) * 0.5f), dw, dh, t);
		ImGui::EndChild();
		ImGui::PopStyleVar(); ImGui::PopStyleColor(2);
	}
	ImGui::Dummy(ImVec2(0, em * 0.2f));
	if (g_intro_done < 0) {
		char go[96]; snprintf(go, sizeof go,
#ifdef __ANDROID__
			"Try a touch now to start playing (by itself in %d s)."
#else
			"Try a touch now, or press any key or button to start playing (by itself in %d s)."
#endif
			, (int)ceil(left > 0 ? left : 0));
		ImGui::PushStyleColor(ImGuiCol_Text, ui::accent); ImGui::TextWrapped("%s", go); ImGui::PopStyleColor();
	} else ImGui::TextUnformatted("Back to the game.");
	ui::muted_wrapped("You don't choose anything here: every way works whenever you like.");
	{	/* (HINT-01) every way to open the menu, as the start hint says it -- the ways this player has now first */
		char body[224]; menu_hint_body(body, sizeof body);
		ImGui::Dummy(ImVec2(0, em * 0.15f));
		ImGui::TextUnformatted("The menu, with every control:");
		for (char *l = body; l && *l;) {
			char *nl = strchr(l, '\n'); if (nl) *nl = 0;
			std::string plain; for (const char *c = l; *c; c++) if (*c != '[' && *c != ']') plain += *c;   /* (no key caps here) */
			ImGui::Bullet(); ui::muted_wrapped(plain.c_str());
			l = nl ? nl + 1 : nullptr;
		}
	}
	ImGui::End();
	ImGui::PopStyleVar();
}
/* ---- the shader prep card and its corner line (this file's header) */
static void fmt_count(char *out, size_t n, int v) {   /* 5837 -> "5,837" */
	char d[16]; snprintf(d, sizeof d, "%d", v); const int len = (int)strlen(d); size_t o = 0;
	for (int i = 0; i < len && o + 1 < n; i++) { if (i && (len - i) % 3 == 0 && o + 1 < n) out[o++] = ','; out[o++] = d[i]; }
	out[o] = 0;
}
static void build_prep_corner(float w, float hgt, int done, int total) {
	char line[64]; snprintf(line, sizeof line, "Building shaders %d%%", total ? (int)(100.0 * done / total) : 0);
	ImFont *font = ImGui::GetFont(); const float fs = ImGui::GetFontSize(), pad = fs * 0.5f;
	const ImVec2 sz = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, line);
	const ImVec2 p0(w - sz.x - 3 * pad, hgt - sz.y - 3 * pad), p1(w - pad, hgt - pad);
	ImDrawList *dl = ImGui::GetBackgroundDrawList();   /* (under the bar and its menus, like the HUD) */
	dl->AddRectFilled(p0, p1, IM_COL32(0, 0, 0, 150), fs * 0.3f);
	dl->AddText(font, fs, ImVec2(p0.x + pad, p0.y + pad * 0.6f), IM_COL32(220, 220, 228, 255), line);
	const float bx0 = p0.x + pad, bx1 = p1.x - pad, by = p1.y - pad * 0.7f;
	dl->AddLine(ImVec2(bx0, by), ImVec2(bx1, by), IM_COL32(255, 255, 255, 50), 2.0f);
	if (total) dl->AddLine(ImVec2(bx0, by), ImVec2(bx0 + (bx1 - bx0) * done / total, by), ui::u32(ui::accent, 1.0f), 2.0f);
}
static void build_prep(void) {
	int done, total; double eta; int ps = 1;
	if (g_prep_demo[0] >= 0) { done = g_prep_demo[0]; total = g_prep_demo[1]; eta = g_prep_demo[2]; }
	else ps = gfx_gpu_shader_prep(&done, &total, &eta);
	if (ps != 1) {   /* the builds are done (or the card was never meant): back to the game */
		g_prep_card = false; g_open = false; g_paused = false; apply_pause();
		if (ps == 3) overlay_toast_titled(ui_tr("toast.shaders_ready"), ui_tr("toast.shaders_body"), 4.0);
		return;
	}
	const ImGuiViewport *vp = ImGui::GetMainViewport(); const float em = ImGui::GetFontSize();
	ImGui::GetBackgroundDrawList()->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y), ui::u32(ui::bg, 0.78f));   /* (the paused game, dimmed behind it) */
	const float cw = fminf(vp->Size.x - 2 * em, 30 * em);
	ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSizeConstraints(ImVec2(cw, 0), ImVec2(cw, vp->Size.y - 2 * em));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 1.4f, em * 1.2f));
	ImGui::Begin("##prepcard", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
	ui::heading("Preparing shaders", em * 1.35f);
	const char *game = std::getenv("RECOMP_GAME_NAME"); char body[256];
	snprintf(body, sizeof body, "Building %s's shaders for this computer, so it plays without pauses. This happens once: later starts are quick.", game && *game ? game : "the game");
	ImGui::TextWrapped("%s", body);
	ImGui::Dummy(ImVec2(0, em * 0.3f));
	char a[16], b[16], over[48]; fmt_count(a, sizeof a, done); fmt_count(b, sizeof b, total); snprintf(over, sizeof over, "%s of %s", a, b);
	ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ui::accent);
	ImGui::ProgressBar(total ? (float)done / (float)total : 0.0f, ImVec2(-1, em * 1.4f), over);
	ImGui::PopStyleColor();
	char left[64];
	if (eta < 0) snprintf(left, sizeof left, "Working out the time left");
	else if (eta < 60) snprintf(left, sizeof left, "Less than a minute left");
	else snprintf(left, sizeof left, "About %d minute%s left", (int)ceil(eta / 60), eta > 60 ? "s" : "");
	ui::muted_wrapped(left);
	ImGui::Dummy(ImVec2(0, em * 0.4f));
	if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
	if (ImGui::Button("Skip")) overlay_close();   /* (closing is Skip: overlay_close) */
	ImGui::Dummy(ImVec2(0, em * 0.2f));
	ui::muted_wrapped("Skipping starts the game now. You may see short pauses until the shaders are built: they keep building while you play.");
	ImGui::End();
	ImGui::PopStyleVar();
}
/* ---- the layout card (overlay_layout_ask): Killzone 1.12 decides at boot whether it plays as a PS TV (every touch action on
 * buttons and sticks, a controller only) or a handheld (touch, with keyboard, mouse or a controller's touch cursor), and
 * keeps it. Touch is the default; the PS TV layout is the player's choice, offered before the title */
static void layout_choose(int v) {
	if (g_layout_remember) { settings_set_int("controller_layout", v); save_settings(); }
	g_layout_card = false; g_layout_ask = 0; g_layout_answer = v;
	g_open = false; g_paused = false; apply_pause();
}
static void build_layout(void) {
	const ImGuiViewport *vp = ImGui::GetMainViewport(); const float em = ImGui::GetFontSize();
	ImGui::GetBackgroundDrawList()->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y), ui::u32(ui::bg, 0.85f));
	const float cw = fminf(vp->Size.x - 2 * em, 34 * em);
	ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSizeConstraints(ImVec2(cw, 0), ImVec2(cw, vp->Size.y - 2 * em));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 1.4f, em * 1.2f));
	ImGui::Begin("##layoutcard", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
	ui::heading("Controller layout", em * 1.35f);
	const char *game = std::getenv("RECOMP_GAME_NAME"); char body[320];
	snprintf(body, sizeof body, "A controller is connected. %s can also play with its own PS TV layout, which puts every touch action on buttons and sticks. It keeps the layout it starts with until you quit.", game && *game ? game : "This game");
	ImGui::TextWrapped("%s", body);
	ImGui::Dummy(ImVec2(0, em * 0.4f));
	const float bw = (ImGui::GetContentRegionAvail().x - em * 0.6f) * 0.5f;
	int chosen = 0;
	ImGui::BeginGroup();
	if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
	if (ui::primary_button("Standard##lc", ImVec2(bw, em * 2.4f))) chosen = 1;
	ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + bw); ui::muted_wrapped("The game as on a handheld. Keyboard, mouse and controller (its touch cursor) all work."); ImGui::PopTextWrapPos();
	ImGui::EndGroup();
	ImGui::SameLine(0, em * 0.6f);
	ImGui::BeginGroup();
	if (ImGui::Button("PS TV##lc", ImVec2(bw, em * 2.4f))) chosen = 2;
	ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + bw); ui::muted_wrapped("Controller only: every action on buttons and sticks. Keyboard and mouse don't play the game in it."); ImGui::PopTextWrapPos();
	ImGui::EndGroup();
	ImGui::Dummy(ImVec2(0, em * 0.4f));
	ImGui::Checkbox("Remember my choice##lc", &g_layout_remember);
	ui::muted_wrapped("Change it later in the menu: Game > Controller layout.");
	ImGui::End();
	ImGui::PopStyleVar();
	if (chosen) layout_choose(chosen);
}
extern "C" int overlay_layout_ask(void) {   /* (the game's thread) */
	if (!g_ctx || !g_has_window) return 1;
	g_layout_answer = 0; g_layout_ask = 1;
	int a; while (!(a = g_layout_answer.load())) { struct timespec ts = {0, 10000000}; nanosleep(&ts, nullptr); }
	return a;
}
/* ---- the quit card (this file's header) */
static void build_quit(void) {
	const ImGuiViewport *vp = ImGui::GetMainViewport(); const float em = ImGui::GetFontSize();
	ImGui::GetBackgroundDrawList()->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y), ui::u32(ui::bg, 0.55f));
	const char *game = std::getenv("RECOMP_GAME_NAME"); char title[160];
	snprintf(title, sizeof title, "Quit %s?", game && *game ? game : "the game");
	ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSizeConstraints(ImVec2(fminf(vp->Size.x - 2 * em, 24 * em), 0), ImVec2(fminf(vp->Size.x - 2 * em, 24 * em), vp->Size.y));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 1.4f, em * 1.2f));
	ImGui::Begin("##quitcard", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
	ui::heading(title, em * 1.35f);
	ui::muted_wrapped("Progress since your last save will be lost.");
	ImGui::Dummy(ImVec2(0, em * 0.3f));
	if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
	if (ui::primary_button("Keep playing")) overlay_close();
	ImGui::SameLine();
	ImGui::PushStyleColor(ImGuiCol_Text, ui::error);
	if (ImGui::Button(quit_label())) g_want_quit = true;
	ImGui::PopStyleColor();
	ImGui::End();
	ImGui::PopStyleVar();
}
void overlay_frame(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, uint32_t w, uint32_t h, double dt_s) {
	/* v182 tick di SEMUA jalur frame: token/cover tidak menunggu
	 * build_closed; cover menang atas menu/prep/layout/quit/panel
	 * (build_closed menggambar cover opak + Lanjut manual). */
	if (g_has_window) fb_launcher_start_tick();
	if (!overlay_is_open()) return;   /* tertutup: overlay_marks yang menggambar cover (tepat satu frame) */
	if (fb_cover_visible()) {
		render_frame(cmd, target, w, h, dt_s, g_has_window, build_closed);
		return;
	}
	render_frame(cmd, target, w, h, dt_s, g_has_window, g_quit_card ? build_quit : g_layout_card ? build_layout : g_prep_card ? build_prep : g_fb_mode_ui ? build_freebattle_mode : build_ui);
}
void overlay_marks(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, uint32_t w, uint32_t h, double dt_s, const OverlayMark *marks, int n, const float rear_rect[4]) {
	metrics_set_window_size((int)w, (int)h);
	if (g_has_window) fb_launcher_start_tick();   /* v182 cover sejak frame pertama, jalur marks juga */
	if (overlay_is_open() && !fb_cover_visible()) return;   /* the menu previews the HUD itself (build_ui: hud_preview_draw); cover tetap digambar build_closed */
	hud_sync_external();   /* (Senran v12) F1 toggled the level: persist hud_display/osd to match */
	/* Senran v14 light HUD: the numbers refresh at 2 Hz, not every present (the panel draws from
	 * its own cache between refreshes; no extra present is forced for it). Fence marks run only
	 * while a GPU row is actually shown. */
	g_full = metrics_osd_level() == 2;
	g_hud_preview_min_y = 0;
	gfx_gpu_fence_set_wanted(g_full && (!hud_gamehub_on() || hud_opt("hud_gpu")) ? 1 : 0);
	{ static double last_refresh = -1; const double now_s = hud_now_s();
	  if (last_refresh < 0 || now_s - last_refresh >= 0.5) {
		last_refresh = now_s;
		g_nosd = metrics_osd_lines(g_osd, 6);
		g_nft = g_nosd > 1 ? metrics_frame_times(g_ft, 240) : 0;   /* more than one line: the full level */
		if (g_full) metrics_snapshot(&g_snap);
	  } }
	/* headless (the dump's HUD check): only with something to show. Windowed: every present -- the bar's
	 * hover and timers, the cursor and the capture flag live in this frame (a frame that draws nothing is
	 * a few microseconds of CPU and no render pass: render_frame) */
	if (!g_has_window && !n && !g_nosd && !(rear_rect && rear_rect[2] > 0)) return;
	g_marks = marks; g_nmarks = n;
	for (int i = 0; i < 4; i++) g_rear[i] = rear_rect ? rear_rect[i] : 0;
	render_frame(cmd, target, w, h, dt_s, g_has_window, build_closed);
}
int overlay_prepare(SDL_GPUCommandBuffer *cmd, uint32_t w, uint32_t h, double dt_s, const OverlayMark *marks, int n, const float rear_rect[4]) {
	g_prepared_dd = nullptr;
	if (g_has_window) fb_launcher_start_tick();   /* v182 jalur fused/prepare HP: token/cover sebelum memilih UI */
	if (fb_cover_visible()) {
		g_prepared_dd = build_prepare_frame(cmd, w, h, dt_s, g_has_window, build_closed);
		return g_prepared_dd != nullptr;
	}
	if (overlay_is_open()) {
		g_prepared_dd = build_prepare_frame(cmd, w, h, dt_s, g_has_window, g_quit_card ? build_quit : g_layout_card ? build_layout : g_prep_card ? build_prep : g_fb_mode_ui ? build_freebattle_mode : build_ui); /* v151: jalur fused/prepare di HP wajib memilih UI Free Battle sendiri; v150 hanya overlay_frame yang memilihnya, jadi di HP yang tampil setting dan UI Free Battle tidak ada (log importer150 seq1-3 UI tercatat dibuka tapi Nelliel tidak melihatnya) */
		return g_prepared_dd != nullptr;
	}
	metrics_set_window_size((int)w, (int)h);
	hud_sync_external();
	g_full = metrics_osd_level() == 2;
	g_hud_preview_min_y = 0;
	gfx_gpu_fence_set_wanted(g_full && (!hud_gamehub_on() || hud_opt("hud_gpu")) ? 1 : 0);
	{ static double last_refresh = -1; const double now_s = hud_now_s();
	  if (last_refresh < 0 || now_s - last_refresh >= 0.5) {
		last_refresh = now_s;
		g_nosd = metrics_osd_lines(g_osd, 6);
		g_nft = g_nosd > 1 ? metrics_frame_times(g_ft, 240) : 0;
		if (g_full) metrics_snapshot(&g_snap);
	  } }
	if (!g_has_window && !n && !g_nosd && !(rear_rect && rear_rect[2] > 0)) return 0;
	g_marks = marks; g_nmarks = n;
	for (int i = 0; i < 4; i++) g_rear[i] = rear_rect ? rear_rect[i] : 0;
	g_prepared_dd = build_prepare_frame(cmd, w, h, dt_s, g_has_window, build_closed);
	return g_prepared_dd != nullptr;
}
/* RECOMP_OVERLAY_DUMP (window.c): deliberately bypasses overlay_is_open() -- this must never be the
 * thing that makes the rest of the host think the menu is open (display.c's pause gate, window.c's
 * input routing and audio mute all key off that flag, not off anything here). `ui` (overlay.h): NULL
 * or "menu" the full menu; "bar" the menu bar down; "Game"/"View"/"Controls"/"Help" the bar with that
 * menu open; "toast" the first-launch hint and the pull tab. */
/* one headless frame of `build`, on a command buffer of its own when drawn (the SDLGPU3 backend keeps one
 * vertex/index buffer set and one texture-upload path per frame: one drawn frame per command buffer, as
 * the interactive present loop does, keeps a later frame's uploads out of an earlier frame's draws) */
static void forced_frame(SDL_GPUDevice *device, SDL_GPUTexture *target, uint32_t w, uint32_t h, bool draw, void (*build)(void)) {
	g_skip_draw = !draw;
	SDL_GPUCommandBuffer *cmd = draw ? SDL_AcquireGPUCommandBuffer(device) : nullptr;
	if (draw && !cmd) { g_skip_draw = false; return; }
	render_frame(cmd, target, w, h, 0, false, build);
	if (cmd) SDL_SubmitGPUCommandBuffer(cmd);
	g_skip_draw = false;
}
void overlay_render_forced(SDL_GPUDevice *device, SDL_GPUTexture *target, uint32_t w, uint32_t h, const char *ui) {
	if (!g_ctx || !device) return;
	g_nmarks = 0; g_rear[2] = 0; g_nosd = 0; g_nft = 0; g_full = false;
	if (!ui || !*ui || !strncmp(ui, "menu", 4)) {
		/* "menu:<tab>" opens the full menu on that page (the tab bar applies a selection on its next layout) */
		if (ui && ui[4] == ':') for (int i = 0; i < TAB_N; i++) if (!strcmp(ui + 5, g_tab_names[i])) g_select_tab = i;
		/* three frames, the last one drawn: a window ImGui has never seen before (every window here, this
		 * context's first and only frame otherwise) renders nothing on its own first Begin/End -- auto-fit
		 * sizing and the font atlas's GPU texture both need one full frame to settle before anything is
		 * visible -- and a tab selection takes one more. The interactive path (overlay_frame) never needs
		 * this: it runs every loop iteration while the menu is open, so the same one-frame blank
		 * self-corrects at ~60 Hz, imperceptibly, on its own. */
		for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_ui);
		return;
	}
	if (!strcmp(ui, "ime")) {   /* (HLE-LIB-05) the IME card with an example dialog */
		imedlg_set_ui_ready(1); imedlg_open("Enter your name", "Player", 16);
		for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, [] { ImGuiIO &io = ImGui::GetIO(); imedlg_ui_build(io.DisplaySize.x, io.DisplaySize.y); });
		imedlg_close(); imedlg_set_ui_ready(g_has_window); return;
	}
	if (!strncmp(ui, "savedlg", 7)) {   /* (SAVEDLG-TOUCH) the save dialog with an example list ("savedlg") or question ("savedlg:yesno"), the on-screen buttons around it */
		savedlg_demo(strcmp(ui, "savedlg:yesno") ? SAVEDLG_LIST : SAVEDLG_YESNO); g_force_osb = true;
		for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, [] { ImGuiIO &io = ImGui::GetIO(); build_osb(ImGui::GetBackgroundDrawList()); savedlg_ui_build(io.DisplaySize.x, io.DisplaySize.y); });
		g_force_osb = false; savedlg_demo(SAVEDLG_NONE); return;
	}
	if (!strcmp(ui, "quit")) { for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_quit); return; }   /* (the quit card) */
	if (!strcmp(ui, "layout")) { for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_layout); return; }   /* (the layout card: RECOMP_GAME_NAME names the game) */
	if (!strcmp(ui, "prep")) { g_prep_demo[0] = 1240; g_prep_demo[1] = 5837; g_prep_demo[2] = 372; for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_prep); g_prep_demo[0] = -1; return; }   /* (the shader prep card, example numbers) */
	if (!strncmp(ui, "intro", 5)) {   /* "intro", "intro:pad", "intro:touch": the touch card with that device highlighted; "@<seconds>" after it, that moment of its loop */
		const char *at = strchr(ui, '@');
		g_intro_dev = !strncmp(ui, "intro:pad", 9) ? DEV_PAD : !strncmp(ui, "intro:touch", 11) ? DEV_TOUCH : DEV_KBM; g_intro_done = -1; g_intro_at = at ? atof(at + 1) : 0;
		for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_intro);
		g_intro_dev = -1; g_intro_at = -1;
		return;
	}
	if (!strncmp(ui, "touch:", 6)) { g_force_touch_badge = !strcmp(ui + 6, "rear") ? 2 : 1; for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_closed); g_force_touch_badge = 0; return; }   /* (UI-02d) the touch badge */
	if (!strcmp(ui, "osb")) { g_force_osb = true; for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_closed); g_force_osb = false; return; }   /* (UI-01n) the on-screen buttons */
	if (!strcmp(ui, "toast")) g_force_toast = true;
	else { g_force_bar = true; if (strcmp(ui, "bar")) {
		const char *colon = strrchr(ui, ':');   /* (U12b fix) "bar:Game" (ui_shots' page names) or bare "Game" (window.c's list): the menu key is the part after the last ':' */
		g_force_menu = colon ? colon + 1 : ui;
	} }
	g_nosd = metrics_osd_lines(g_osd, 6);   /* the HUD too (RECOMP_OSD), in the same frame as the bar so it layers as it does live: under it */
	g_nft = g_nosd > 1 ? metrics_frame_times(g_ft, 240) : 0;
	g_full = metrics_osd_level() == 2; if (g_full) metrics_snapshot(&g_snap);
	/* three frames: the bar's first, its menu popup's auto-fit on the second, and only the settled third
	 * drawn (the texture is LOADed into, so drawing all three would stack the bar's translucency) */
	for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_closed);
	g_nosd = 0; g_nft = 0; g_full = false;
	/* then put the closed state back the way a run finds it, inside one more (undrawn) frame so an open
	 * menu popup is closed through ImGui itself, not left in its popup stack */
	g_force_bar = false; g_force_menu = nullptr; g_bar_vis = 0; g_bar_want = false; g_toast_until = -1e9; g_tab_a = 0; g_dismiss_req = true;
	forced_frame(device, target, w, h, false, build_closed);
}
