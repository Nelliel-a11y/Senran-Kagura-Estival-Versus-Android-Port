#pragma once
/* the shared settings keys' defaults where a game reads no value (runtime/core/settings.h's keys; the consumers' own).
 * One table for both consumers (UI QUEUE U7 moved it out of launcher/hub.cpp): the launcher's per-game settings
 * ("(shared: …)" when a game file holds no value) and the in-game menu's "default" marks on rows (overlay.cpp).
 * The values must not change -- the launcher's display depends on them. */
#include <cstring>
#include <string>
#include "../core/platform_defaults.h"
inline const char *setting_default(const char *k) {
	static const struct { const char *k, *v; } d[] = {
		{"render_scale", "1"}, {"render_scale_mode", "0"}, {"framegen", "0"},
		{"fullscreen", "0"}, {"aspect_ratio", "native"}, {"hud_layout", "edges"},
		{"aspect", "fit"}, {"frame_rate", "30"}, {"post_aa", "1"}, {"sharpen", "0.35"}, {"anisotropy", DEFAULT_ANISOTROPY_STR},
		{"shadow_filter", "1"}, {"full_res_world", "1"}, {"ssao", "1"}, {"ssao_strength", "1"}, {"osd", "0"},
		/* (Senran v12) the performance HUD: hud_display's saved value wins over the Setup env (overlay.cpp/metrics.c);
		 * hud_perf_layout 0 vertical / 1 horizontal (NOT hud_layout: the game's 2D HUD), hud_x/hud_y 0..1 of the travel */
		{"hud_display", "0"}, {"hud_cpu", "1"}, {"hud_gpu", "1"}, {"hud_power", "1"}, {"hud_fps", "1"},
		{"hud_graph", "1"}, {"hud_ram", "1"}, {"hud_tmp", "1"}, {"hud_perf_layout", "0"}, {"hud_x", "0"}, {"hud_y", "0"},
		{"hud_scale_w", "1"}, {"hud_scale_h", "1"}, /* Senran v48: panel length/width scales 0.5..2 */
		/* Senran v81: Lowest items (defaults = v80 behaviour) + HUD opacity */
		{"effect_scale", "1"}, {"effects_mode", "0"}, {"shadow_mode", "0"}, {"sub3d_scale", "0"}, {"lean_present", "0"}, {"post_fast", "0"}, {"mapped_cache", "1"}, {"mob_res_pct", "100"}, {"mob_low", "0"}, {"mob_low_pct", "100"}, {"freq_test", "0"}, {"adpf", "1"}, {"diag_hitch", "0"}, {"present_pacing", "1"}, {"texture_budget_mb", "256"}, {"thread_mode", "0"}, {"audio_backend", "0"}, {"audio_latency", "0"} /* default SDL low latency fresh; nilai tersimpan menang */,
		{"hud_opacity", "1"}, {"hud_background", "0"}, {"hud_bg_opacity", "0.65"}, {"smart_enhance", "0"},
		{"input_mode", "auto"}, {"mouse_look", "1"}, {"raw_look", "1"}, {"mouse_sens", "1"},
		{"mouse_invert", "0"}, {"shoulder_buttons", "triggers"}, {"touch_cursor_speed", "1"}, {"osb", "auto"}, {"osb_size", "1"},
		{"osb_alpha", "0.5"}, {"osb_layout_preset", "standard"}, {"osb_vibrate", "0"}, {"osb_touch_mode", "mobile"}, {"osb_mobile_dpad", "1"}, {"osb_edit", "0"}, {"vita_touch", "1"}, {"gyro", "1"},
		{"gyro_pose", "upright"}, {"gyro_sens", "1"}, {"stick_l_sens", "1"}, {"stick_l_dead", "0"}, {"stick_r_sens", "1"}, {"stick_r_dead", "0"}, {"camera_sens", "100"}, {"camera_area", "full"} /* v108: full-screen camera swipe default */, {"macro_step_delay_ms", "300"} /* v123: Frantic R->Triangle / Aerial R->Circle step delay */, {"volume", "1"}, {"online_id", ""}, {"online", "1"},
		{"camera", "light"}, {"save_dialog", "ask"}, {"audio_sync_trim_ms", "0"}, {"audio_buffers", "1"}, {"game_lang", "auto"},
		/* baris in-game yang dulu tidak punya tanda default: nilai = default konsumennya.
		 * freq_test=0 (Mode performa mati), mapped_cache=1 (Cache mapped nyala semua HP),
		 * diag_hitch=0 (Log frame lambat mati) ada di tabel di atas; nilai tersimpan selalu menang. */
		{"menu_lang", "auto"}, {"perf_log", "0"}, {"smart_mode", "0"}, {"smart_sat", "100"}, {"smart_sharp", "100"},
		{"smart_contrast", "100"}, {"smart_bright", "0"}, {"osb_labels", "1"}, {"analog_follow", "fixed"},
		{"skip_mission_intros", "0"}, {"controller_layout", "0"}, {"private_server", ""}};
	for (const auto &e : d) if (!strcmp(e.k, k)) return e.v;
	return nullptr;
}
inline const char *setting_default(const std::string &k) { return setting_default(k.c_str()); }
