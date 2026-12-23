/*
 * Project Nativ's look, shared by the launcher (launcher/hub.cpp) and the in-game overlay (host/overlay.cpp): one
 * palette (a dark slate ground, warm off-white text, the amber the in-game badges use as the accent), the
 * system's own UI face, the logo (drawn, so it's sharp at any size: assets/brand/make.py's geometry), and the
 * few controls both draw the same way -- the one primary button a view offers, a segmented choice, status
 * dots, and settings rows (a label with a line of explanation on the left, its control on the right).
 * Header-only C++ over Dear ImGui.
 */
#ifndef ATIV_UI_THEME_H
#define ATIV_UI_THEME_H
#include "imgui.h"
#include "imgui_internal.h"   /* (UI-03: SetFocusID, the nav state) */
#include "ui_text.h"   /* (U12b) ui_tr for the toggle's Off/On */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <sys/stat.h>

namespace ui {
/* Senran v81: liquid-glass tint (deep teal-navy, translucent window,
 * pale cyan edge) matching the launcher dialogs; amber accent kept. */
/* Senran v109 mockup palette (Nelliel 2026-12-17): deep navy seigaiha,
 * dark brown panel, red tab/banner plates, gold active plates, cream text. */
inline const ImVec4 bg(0.035f, 0.09f, 0.16f, 0.97f), surface(0.09f, 0.065f, 0.045f, 0.98f), card(0.16f, 0.10f, 0.07f, 0.95f),
	card_hi(0.23f, 0.15f, 0.10f, 0.97f), border(0.78f, 0.60f, 0.30f, 0.55f), text(0.98f, 0.94f, 0.85f, 1), muted(0.82f, 0.76f, 0.66f, 1),
	accent(0.94f, 0.72f, 0.30f, 1), accent_hi(1.0f, 0.83f, 0.42f, 1), accent_ink(0.16f, 0.09f, 0.03f, 1),
	plate_red(0.62f, 0.16f, 0.10f, 1), plate_red_hi(0.78f, 0.22f, 0.12f, 1),
	ready(0.345f, 0.761f, 0.545f, 1), warn(0.910f, 0.639f, 0.239f, 1), error(0.898f, 0.376f, 0.353f, 1);
inline ImVec4 with_alpha(const ImVec4 &c, float a) { return ImVec4(c.x, c.y, c.z, c.w * a); }
inline ImU32 u32(const ImVec4 &c, float a = 1) { return ImGui::GetColorU32(with_alpha(c, a)); }

/* Senran v110: settings skin plates (Nelliel's UI-element sheet, atlas in
 * overlay.cpp). The overlay registers skin_plate_draw; every plate control
 * below draws the real plate image behind its (localized) label, and falls
 * back to the flat palette when no drawer is registered / atlas failed.
 * Kinds match atlas cells in make_settings_skin.py. */
enum PlateKind { PLATE_PANEL, PLATE_CORNER, PLATE_ROPE, PLATE_EDGE, PLATE_TAB_ON, PLATE_TAB_OFF,
	PLATE_BANNER, PLATE_RESUME, PLATE_OFF, PLATE_ON, PLATE_CHECK_ON, PLATE_CHECK_OFF,
	PLATE_GOLD, PLATE_BROWN, PLATE_CAPTURE, PLATE_QUIT, PLATE_TRACK, PLATE_KNOB,
	PLATE_DIVIDER, PLATE_RIBBON };
inline bool (*skin_plate)(ImDrawList *dl, int kind, ImVec2 p0, ImVec2 p1, bool flip_x, bool flip_y, float alpha) = nullptr;
inline bool plate_draw(ImDrawList *dl, int kind, ImVec2 p0, ImVec2 p1, bool fx = false, bool fy = false) {
	/* v111: style Alpha rides along, so a disabled plate dims like its label */
	return skin_plate && skin_plate(dl, kind, p0, p1, fx, fy, ImGui::GetStyle().Alpha);
}
/* v111: the sheet plates carry baked borders/ornaments inside their cell,
 * so plate text needs more inset than a flat button or it touches/clips
 * into the ornament (v110 screenshot: Lanjut, Sinematik). One pad rule for
 * every plate control and every width computed for one. */
inline float plate_pad_x(void) { return ImGui::GetStyle().FramePadding.x + ImGui::GetFontSize() * 0.5f; }
inline float plate_width(const char *label) { return ImGui::CalcTextSize(label, nullptr, true).x + 2.0f * plate_pad_x(); }
inline float plate_height(void) { return ImGui::GetFrameHeight() * 1.14f; }
/* a button on a skin plate: plate image first, transparent ImGui button
 * (label + hit/nav) over it. Size (0,0) = label + frame padding, as Button. */
inline bool plate_button(const char *label, int kind, const ImVec4 &ink, ImVec2 size = ImVec2(0, 0)) {
	const ImVec2 p = ImGui::GetCursorScreenPos();
	ImVec2 sz = size;
	if (sz.x <= 0) sz.x = plate_width(label);
	if (sz.y <= 0) sz.y = plate_height();
	const bool drew = plate_draw(ImGui::GetWindowDrawList(), kind, p, ImVec2(p.x + sz.x, p.y + sz.y));
	if (!drew) {   /* flat fallback, same colours as before v110 */
		ImGui::PushStyleColor(ImGuiCol_Button, kind == PLATE_TAB_ON || kind == PLATE_QUIT ? plate_red : kind == PLATE_RESUME || kind == PLATE_GOLD || kind == PLATE_ON ? accent : card);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, card_hi);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, accent);
		ImGui::PushStyleColor(ImGuiCol_Text, ink);
		bool r = ImGui::Button(label, sz);
		ImGui::PopStyleColor(4);
		return r;
	}
	const ImVec4 clear(0, 0, 0, 0);
	ImGui::PushStyleColor(ImGuiCol_Button, clear); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, with_alpha(accent_hi, 0.18f));
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, with_alpha(accent_hi, 0.30f)); ImGui::PushStyleColor(ImGuiCol_Text, ink);
	bool r = ImGui::Button(label, sz);
	ImGui::PopStyleColor(4);
	return r;
}

/* the style: sizes in points at font_size, scaled by the display's content scale */
inline void apply(float font_size, float scale) {
	ImGuiStyle &st = ImGui::GetStyle();
	ImGui::StyleColorsDark();
	st.FontSizeBase = font_size; st.FontScaleDpi = scale;
	const float k = font_size / 16.0f;
	st.WindowPadding = ImVec2(22 * k, 18 * k); st.FramePadding = ImVec2(14 * k, 7 * k); st.ItemSpacing = ImVec2(12 * k, 9 * k);
	st.ItemInnerSpacing = ImVec2(8 * k, 6 * k); st.CellPadding = ImVec2(10 * k, 7 * k); st.SeparatorTextPadding = ImVec2(0, 6 * k);
	st.WindowRounding = 18 * k; st.ChildRounding = 14 * k; st.FrameRounding = 14 * k; st.PopupRounding = 14 * k; st.GrabRounding = 999 * k;
	st.ScrollbarRounding = 14 * k; st.TabRounding = 14 * k; st.GrabMinSize = 14 * k; st.ScrollbarSize = 11 * k;
	st.WindowBorderSize = 1; st.ChildBorderSize = 1; st.PopupBorderSize = 1; st.FrameBorderSize = 0; st.TabBorderSize = 0;
	ImVec4 *c = st.Colors;
	c[ImGuiCol_Text] = text; c[ImGuiCol_TextDisabled] = muted; c[ImGuiCol_WindowBg] = bg; c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
	c[ImGuiCol_PopupBg] = surface; c[ImGuiCol_Border] = border; c[ImGuiCol_FrameBg] = card; c[ImGuiCol_FrameBgHovered] = card_hi;
	c[ImGuiCol_FrameBgActive] = card_hi; c[ImGuiCol_Button] = card_hi; c[ImGuiCol_ButtonHovered] = ImVec4(0.20f, 0.22f, 0.27f, 1);
	c[ImGuiCol_ButtonActive] = ImVec4(0.24f, 0.26f, 0.32f, 1); c[ImGuiCol_Header] = card_hi; c[ImGuiCol_HeaderHovered] = ImVec4(0.20f, 0.22f, 0.27f, 1);
	c[ImGuiCol_HeaderActive] = ImVec4(0.24f, 0.26f, 0.32f, 1); c[ImGuiCol_Separator] = border; c[ImGuiCol_SeparatorHovered] = border;
	c[ImGuiCol_CheckMark] = accent; c[ImGuiCol_SliderGrab] = accent; c[ImGuiCol_SliderGrabActive] = accent_hi; c[ImGuiCol_TextLink] = accent;
	c[ImGuiCol_TitleBg] = surface; c[ImGuiCol_TitleBgActive] = surface; c[ImGuiCol_MenuBarBg] = surface; c[ImGuiCol_Tab] = card;
	c[ImGuiCol_TabHovered] = card_hi; c[ImGuiCol_TabSelected] = card_hi; c[ImGuiCol_TabSelectedOverline] = accent;
	c[ImGuiCol_TableHeaderBg] = card; c[ImGuiCol_TableBorderLight] = border; c[ImGuiCol_TableBorderStrong] = border;
	c[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0); c[ImGuiCol_TableRowBgAlt] = ImVec4(1, 1, 1, 0.025f);
	c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.02f, 0.02f, 0.03f, 0.72f); c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
	c[ImGuiCol_ScrollbarGrab] = card_hi; c[ImGuiCol_NavCursor] = accent; c[ImGuiCol_ResizeGrip] = ImVec4(0, 0, 0, 0);
	st.ScaleAllSizes(scale);
}
/* the system's own UI face, read at run time (nothing shipped): San Francisco, Segoe UI, a common Linux sans;
 * ImGui's built-in vector font when none is there. ImGui 1.92's fonts size themselves: one face, any size */
inline ImFont *load_system_font(ImGuiIO &io) {
	static const char *const faces[] = {"/System/Library/Fonts/SFNS.ttf", "/System/Library/Fonts/Helvetica.ttc", "C:\\Windows\\Fonts\\segoeui.ttf",
		"/usr/share/fonts/noto/NotoSans-Regular.ttf", "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf",
		"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/cantarell/Cantarell-VF.otf", 0};
	ImFont *font = nullptr;
	for (int i = 0; faces[i] && !font; i++) { struct stat st; if (stat(faces[i], &st) == 0) font = io.Fonts->AddFontFromFileTTF(faces[i], 0, nullptr, io.Fonts->GetGlyphRangesDefault()); }   /* (U12a: the default ranges -- Basic Latin + Latin-1 -- are the catalog's contract: English and German both; ui_text_test asserts every string stays in them) */
	if (!font) font = io.Fonts->AddFontDefaultVector();
	/* (UI-05) names the catalog doesn't write -- a game's title, a device's name -- may be Chinese, Japanese or Korean: the
	 * system's CJK faces merged in behind it (ImGui 1.92 loads each glyph as it is first drawn, from the first face that has
	 * it). One face per script group, the first one found; nothing shipped. None there: text_drawable() says so. */
	static const char *const han[] = {"C:\\Windows\\Fonts\\msyh.ttc", "C:\\Windows\\Fonts\\YuGothR.ttc", "C:\\Windows\\Fonts\\msjh.ttc",
		"/System/Library/Fonts/PingFang.ttc", "/System/Library/Fonts/Hiragino Sans GB.ttc",
		"/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc", "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
		"/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc", "/usr/share/fonts/noto-cjk/NotoSansCJKsc-Regular.otf", 0};
	static const char *const hangul[] = {"C:\\Windows\\Fonts\\malgun.ttf", "/System/Library/Fonts/AppleSDGothicNeo.ttc", 0};   /* (a Noto CJK face above has Hangul already) */
	const char *picked = nullptr;
	if (const char *e = getenv("ATIV_SHOT_NO_CJK")) if (*e == '1') return font;   /* (a screenshot run as on a system without them: the title-id fallback) */
	for (const char *const *grp : {han, hangul})
		for (int i = 0; grp[i]; i++) {
			struct stat st; if (stat(grp[i], &st) != 0) continue;
			if (grp == hangul && picked && strstr(picked, "Noto")) break;
			ImFontConfig cfg; cfg.MergeMode = true;
			if (io.Fonts->AddFontFromFileTTF(grp[i], 0, &cfg, nullptr)) { if (grp == han) picked = grp[i]; break; }
		}
	return font;
}
/* (UI-05) can the face draw every character of s (UTF-8)? A name it can't is better shown another way (the launcher: the
 * game's title id) than as boxes / question marks */
inline bool text_drawable(const char *s) {
	if (!ImGui::GetCurrentContext()) return true;   /* (no window: the launcher's command line -- nativ --list, --play -- has no fonts to ask; GetIO would read through null) */
	ImGuiIO &io = ImGui::GetIO();
	if (io.Fonts->Fonts.Size == 0) return true;
	ImFont *f = io.Fonts->Fonts[0];
	for (const char *p = s; *p;) {
		unsigned int c = 0; const int n = ImTextCharFromUtf8(&c, p, nullptr);
		if (n <= 0 || c == IM_UNICODE_CODEPOINT_INVALID || c > IM_UNICODE_CODEPOINT_MAX) return false;
		p += n;
		if (c >= 0x80 && !f->IsGlyphInFont((ImWchar)c)) return false;
	}
	return true;
}

inline bool primary_button(const char *label, ImVec2 size = ImVec2(0, 0)) {   /* v110: gold Resume plate */
	return plate_button(label, PLATE_RESUME, accent_ink, size);
}
/* a choice of n as one joined control; true when it changes. ids: labels may carry "##" suffixes.
 * (2026-11-07: wraps to the next line when the row would overflow the column -- six widescreen
 * segments clipped at 1280x800's narrower settings column before this.) */
/* (UI-03) one pad flow for every choice: up / down reach a choice ON its current value (a focus arriving from another row
 * is moved there -- it never lands on, nor picks, a neighbour by where it came from), left / right (or up / down
 * through a list that stacks) pick the value as they move, Cross on one picks it too; a mouse or a finger click as
 * before. The focus a group had last frame is kept in ImGui's state storage, keyed by the group's first label. */
/* (UI-04: this rule now is only the tabs' -- a row of tabs is where you are, not a value; every value is ui::segmented below) */
inline bool tabs_row(const char *const *labels, int n, int *v) {
	bool ch = false;
	ImGuiContext &g = *GImGui;
	const ImGuiID key = ImGui::GetID(labels[0]) ^ 0x5e6d0001u;
	ImGuiStorage *st = ImGui::GetStateStorage();
	const int prev = st->GetInt(key, -1);
	const bool pad_nav = g.NavCursorVisible && (g.NavInputSource == ImGuiInputSource_Gamepad || g.NavInputSource == ImGuiInputSource_Keyboard);
	int fi = -1; ImGuiID cur_id = 0;
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x * 0.25f, 0));
	const float sp = ImGui::GetStyle().ItemSpacing.x, avail = ImGui::GetContentRegionAvail().x, x0 = ImGui::GetCursorPosX();
	/* v111: tabs share the panel width equally (aligned plates, no ragged
	 * left cluster); a tab row is one D-pad stop as before */
	const bool row_stop = pad_nav && n > 1;
	const float w = n > 0 ? (avail - sp * (n - 1)) / n : avail;
	const float h = ImGui::GetFontSize() * 1.72f;
	for (int i = 0; i < n; i++) {
		if (i) ImGui::SameLine(0, sp);
		bool on = *v == i;
		/* v110: active/inactive tab plates from the sheet */
		const bool nonav = row_stop && !on;
		if (nonav) ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
		if (plate_button(labels[i], on ? PLATE_TAB_ON : PLATE_TAB_OFF,
		                 on ? ImVec4(1.0f, 0.92f, 0.72f, 1) : muted, ImVec2(w, h)) && !on) { *v = i; ch = true; }
		if (nonav) ImGui::PopItemFlag();
		if (ImGui::IsItemFocused()) fi = i;
		if (i == *v) cur_id = ImGui::GetItemID();
		(void)x0;
	}
	ImGui::PopStyleVar();
	int keep = fi;
	const bool following = prev == -2 && cur_id && row_stop;   /* (the frame after a left / right pick: the focus follows the value) */
	if (following) { ImGui::SetFocusID(cur_id, ImGui::GetCurrentWindow()); ImGui::SetNavCursorVisible(true); keep = *v; }   /* (SetFocusID hides the nav cursor: the next press would no longer count as a pad press) */
	else if (fi >= 0 && pad_nav && !ch) {
		if (prev < 0) { if (fi != *v && cur_id) { ImGui::SetFocusID(cur_id, ImGui::GetCurrentWindow()); keep = *v; } }   /* (arrived: onto the value) */
		else if (fi != prev && fi != *v) { *v = fi; ch = true; }   /* (moved within: that value) */
	}
	if (row_stop && !ch && (following || (fi >= 0 && fi == *v))) {   /* left / right on the value: the next / previous one (no wrap), the focus stays on the choice -- also in the frame the focus is still following (a quick second press is not lost) */
		int dir = 0;
		if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true) || ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true)) dir = -1;
		if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true) || ImGui::IsKeyPressed(ImGuiKey_RightArrow, true)) dir = 1;
		if (dir && *v + dir >= 0 && *v + dir < n) { *v += dir; ch = true; keep = -2; ImGui::NavMoveRequestCancel(); }
		else if (dir) ImGui::NavMoveRequestCancel();   /* (at an end: stay, not off to a neighbour row) */
	}
	st->SetInt(key, keep);
	return ch;
}

/* (UI-04) a value changes only when the player says so (the owner, 2026-11-10: "wieso muss ich mit controller nicht die
 * Auswahl der Optionen mit X o.ä. bestätigen? ... ich navigiere ja durch das Menü"). With the pad (or the arrow keys):
 * moving never changes a value -- a choice, a list or a slider is ONE stop, on its current value; Cross (Enter, Space)
 * opens it for editing: the D-pad then picks (all four ways), Cross takes the pick, Circle (Esc) leaves the old
 * value; an Off / On switch flips on Cross. A mouse click or a finger picks directly, as before.
 * While editing, the control is ImGui's active item (an id of its own): ImGui's D-pad navigation stops (all four
 * directions "used" by it), ImGui's own Circle / Esc only ends it, and every "an item was busy last frame" check the
 * menus have (B goes up a level, L1 / R1 step the tabs) leaves that press to the edit. */
struct edit_t { ImGuiID id = 0; int cand = 0; float orig = 0; };
inline edit_t g_edit;
inline int g_value_focus_frame = -1;   /* the frame a value control last had the focus (the foot's hints: "Cross Change") */
inline bool editing(void) { return g_edit.id && GImGui->ActiveId == g_edit.id; }
/* (UI-05) scrolling has ONE rule: the list follows the focus only in a frame the pad / the keys moved it (ImGui's nav moved
 * it, or a control put it on an edit's pick / back on its value) -- never because of the wheel, a swipe or a click: a
 * focused item scrolled away by the wheel pulled the list back each frame (the owner: "Wieso kann man manchmal im
 * Launcher nicht scrollen?") */
inline int g_focus_set_frame = -100;
inline bool nav_just_moved(void) { return GImGui->NavJustMovedToId != 0 || g_focus_set_frame >= ImGui::GetFrameCount() - 1; }
inline void focus_set(ImGuiID id, ImGuiWindow *win) { ImGui::SetFocusID(id, win); ImGui::SetNavCursorVisible(true); g_focus_set_frame = ImGui::GetFrameCount(); }
inline bool value_focused(void) { return g_value_focus_frame == ImGui::GetFrameCount(); }
inline bool nav_by_pad(void) {   /* the focus is moved by the pad or the keys (not the mouse, not a finger) */
	const ImGuiContext &g = *GImGui;
	return g.NavCursorVisible && (g.NavInputSource == ImGuiInputSource_Gamepad || g.NavInputSource == ImGuiInputSource_Keyboard);
}
inline void edit_begin(ImGuiID id) {
	ImGuiContext &g = *GImGui; const ImGuiInputSource src = g.NavInputSource;
	g_edit.id = id;
	ImGui::SetActiveID(id, ImGui::GetCurrentWindow());
	g.ActiveIdSource = src; g.ActiveIdUsingNavDirMask = (1 << ImGuiDir_COUNT) - 1;
	ImGui::SetNavCursorVisible(true);
}
inline void edit_keep(void) { ImGui::KeepAliveID(g_edit.id); GImGui->ActiveIdUsingNavDirMask = (1 << ImGuiDir_COUNT) - 1; }
inline void edit_end(void) { if (GImGui->ActiveId == g_edit.id) ImGui::ClearActiveID(); g_edit.id = 0; }
inline bool edit_ok_pressed(void) {
	return ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)
	    || ImGui::IsKeyPressed(ImGuiKey_Space, false);
}
inline int edit_step_pressed(bool vertical_too) {   /* -1 / +1 (held: repeats) */
	int d = 0;
	if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true) || ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true)) d = -1;
	if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true) || ImGui::IsKeyPressed(ImGuiKey_RightArrow, true)) d = 1;
	if (vertical_too) {
		if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp, true) || ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) d = -1;
		if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, true) || ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) d = 1;
	}
	return d;
}
/* left / right on a value that isn't being edited: nothing (not off to whatever lies that way) */
inline void sideways_stays(void) {
	if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true) || ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true)
	    || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true) || ImGui::IsKeyPressed(ImGuiKey_RightArrow, true)) ImGui::NavMoveRequestCancel();
}
inline void edit_frame(ImVec2 a, ImVec2 b) {   /* the mark of a control being edited: an amber frame around it */
	const float k = ImGui::GetFontSize() * 0.18f;
	ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x - k, a.y - k), ImVec2(b.x + k, b.y + k), u32(accent), ImGui::GetStyle().FrameRounding + k, 0, ImMax(2.0f, k * 0.8f));
}
/* a choice of n as one joined control (wrapping to more lines, down to one value a line: a list); true when *v changes.
 * ids: labels may carry "##" suffixes. switch_: an Off / On pair -- Cross flips it, no edit (ui::toggle).
 * (2026-11-07: wraps to the next line when the row would overflow the column -- six widescreen segments clipped at
 * 1280x800's narrower settings column before this.) */
inline bool segmented(const char *const *labels, int n, int *v, bool switch_ = false, const char *id = nullptr) {
	/* v173: explicit id separates rows whose visible labels repeat
	 * (Free Battle Level Normal vs AI Normal -> ImGui conflicting ID,
	 * Nelliel screenshot). PushID covers segments, chevrons, edit id. */
	if (id) ImGui::PushID(id);
	ImGuiContext &g = *GImGui;
	bool ch = false;
	const ImGuiID eid = ImGui::GetID(id ? id : labels[0]) ^ 0x5e6d0004u;
	bool ed = g_edit.id == eid, refocus = false;
	if (ed && g.ActiveId != eid) { g_edit.id = 0; ed = false; refocus = g.ActiveId == 0; }   /* (Circle / Esc, or a click elsewhere: the value stays as it was) */
	const bool pad = nav_by_pad() || ed;
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x * 0.25f, 0));
	const float sp = ImGui::GetStyle().ItemSpacing.x, avail = ImGui::GetContentRegionAvail().x, x0 = ImGui::GetCursorPosX();
	if (ed) {   /* (read before drawing: this frame shows the pick) */
		edit_keep();
		const int d = edit_step_pressed(true);   /* (every direction: up / left the one before, down / right the next -- a choice that wraps reads on) */
		if (d && g_edit.cand + d >= 0 && g_edit.cand + d < n) g_edit.cand += d;
		if (edit_ok_pressed()) {
			if (g_edit.cand != *v) { *v = g_edit.cand; ch = true; }
			edit_end(); ed = false;
		}
	}
	const int cand = ed ? g_edit.cand : *v;
	/* v109 J-Stars row shape: < value > -- chevrons cycle (wrap), the plates
	 * between them still pick directly; chevrons are not a pad stop. */
	const float em = ImGui::GetFontSize();
	const float chev_w = ImGui::CalcTextSize("<").x + 2.0f * (ImGui::GetStyle().FramePadding.x + em * 0.22f);
	int chev = 0;
	ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
	{ char cid[96]; snprintf(cid, sizeof cid, "<##chev%s", id ? id : labels[0]);
	  if (plate_button(cid, PLATE_BROWN, text, ImVec2(chev_w, plate_height()))) chev = -1; }
	ImGui::PopItemFlag();
	ImGui::SameLine(0, sp);
	const float seg_x0 = ImGui::GetCursorPosX();
	float xnext = seg_x0;
	int fi = -1; ImGuiID cur_id = 0, cand_id = 0; ImVec2 mn(FLT_MAX, FLT_MAX), mx(-FLT_MAX, -FLT_MAX);
	bool nav_press = false; int clicked = -1;
	ImGuiWindow *win = ImGui::GetCurrentWindow();
	const float seg_avail = avail - 2.0f * (chev_w + sp) > chev_w ? avail - 2.0f * (chev_w + sp) : avail;
	/* v111: segment widths from the plate pad rule; a row that only just
	 * overflows (Mode warna: Standar/Vivid/Sinematik/Kustom wrapped Kustom
	 * to a ragged second line in v110) shrinks its padding to fit one
	 * aligned row instead of wrapping. Long lists (game language) and
	 * big overflows still wrap as before. */
	float seg_w[16]; const bool seg_fit = n <= 16;
	if (seg_fit) {
		float total = sp * (n - 1 > 0 ? n - 1 : 0);
		for (int i = 0; i < n; i++) { seg_w[i] = plate_width(labels[i]); total += seg_w[i]; }
		if (total > seg_avail && total <= seg_avail * 1.35f && n <= 6) {
			const float room = seg_avail - sp * (n - 1);
			float floor_total = 0;
			for (int i = 0; i < n; i++) floor_total += ImGui::CalcTextSize(labels[i], nullptr, true).x + em * 1.05f;   /* v114: ornament-safe floor (Nyala clipped at 0.55) */
			for (int i = 0; i < n; i++) {
				const float fl = ImGui::CalcTextSize(labels[i], nullptr, true).x + em * 1.05f;
				seg_w[i] = floor_total <= room
					? fl + (seg_w[i] - fl) * (room - floor_total) / (total - sp * (n - 1) - floor_total > 0 ? total - sp * (n - 1) - floor_total : 1.0f)
					: fl * room / floor_total;
			}
		}
	}
	for (int i = 0; i < n; i++) {
		/* Senran v49: cap one segment at the column width (a long device name clipped the
		 * right edge on the phone; the button stays tappable, its text clips inside) */
		float w = seg_fit ? seg_w[i] : plate_width(labels[i]);
		if (w > seg_avail) w = seg_avail;
		const bool same = i && (xnext + w <= seg_x0 + seg_avail + 0.5f);
		if (same) ImGui::SameLine(0, sp);
		const float placed = same ? xnext : seg_x0;
		const bool on = *v == i, pick = ed && cand == i;
		/* v110 plates: Off/On pair for a switch, gold (Vertical) / brown
		 * (Horizontal) plates for a value choice */
		const int kind = switch_ ? (on ? PLATE_ON : PLATE_OFF) : (pick || on ? PLATE_GOLD : PLATE_BROWN);
		/* only the current value is a stop for the pad: the choice is one row, also a list or one that wraps (UI-03, NIGHT-02) */
		const bool nonav = pad && !ed && !on;
		if (nonav) ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
		if (plate_button(labels[i], kind, pick || on ? accent_ink : muted, ImVec2(w, plate_height()))) {
			if (g.ActiveId == ImGui::GetItemID() && g.ActiveIdSource != ImGuiInputSource_Mouse) nav_press = true;   /* (Cross / Enter: pressed by the nav) */
			else clicked = i;   /* (a click or a tap: that value) */
		}
		if (nonav) ImGui::PopItemFlag();
		if (ImGui::IsItemFocused()) fi = i;
		if (on) cur_id = ImGui::GetItemID();
		if (i == cand) cand_id = ImGui::GetItemID();
		/* the pad's focus: on the pick while editing; back on the value after an edit */
		if ((ed && i == cand && g.NavId != cand_id) || (!ed && refocus && on && g.NavId != cur_id)) focus_set(ImGui::GetItemID(), win);
		mn = ImMin(mn, ImGui::GetItemRectMin()); mx = ImMax(mx, ImGui::GetItemRectMax());
		xnext = placed + w + sp;
	}
	ImGui::SameLine(0, sp);
	ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
	{ char cid[96]; snprintf(cid, sizeof cid, ">##chev%s", id ? id : labels[0]);
	  if (plate_button(cid, PLATE_BROWN, text, ImVec2(chev_w, plate_height()))) chev = 1; }
	ImGui::PopItemFlag();
	ImGui::PopStyleVar();
	if (chev && n > 0) { if (ed) { edit_end(); ed = false; } *v = (*v + chev + n) % n; ch = true; }
	else if (clicked >= 0) {
		if (ed) { edit_end(); ed = false; }
		if (clicked != *v) { *v = clicked; ch = true; }
	} else if (nav_press && !ch) {
		if (switch_) { *v = *v ? 0 : 1; ch = true; }   /* (an Off / On switch: Cross flips it; the focus moves onto the new value next frame) */
		else { g_edit.cand = *v; g_edit.orig = (float)*v; edit_begin(eid); ed = true; }
	}
	if (ed) edit_frame(mn, mx);   /* the mark of the edit */
	else if (pad && cur_id && !ch && fi >= 0 && fi != *v) focus_set(cur_id, win);   /* (a focus that came in sideways, or stayed on a flipped switch's old value: onto the value) */
	if (fi >= 0 || ed) {
		g_value_focus_frame = ImGui::GetFrameCount();
		if (!ed && pad) sideways_stays();
	}
	if (id) ImGui::PopID();
	return ch;
}
/* (UI-03) in a scrolling list of rows (call it last, inside its window): the focused control is kept in view with a margin
 * of rows below and above it, so a D-pad press always moves to the next one -- with the next one out of view, ImGui
 * spent the press scrolling to it first, and the player pressed twice (the walk test's "stalls"). (UI-05: only in a frame
 * the focus moved by the pad / the keys -- nav_just_moved -- so the wheel and a swipe scroll freely) */
inline void nav_keep_visible(float margin_rows = 2.5f) {
	ImGuiContext &g = *GImGui; ImGuiWindow *w = ImGui::GetCurrentWindow();
	if (!g.NavId || !g.NavWindow || !g.NavCursorVisible || !nav_just_moved()) return;
	/* v80: the focused control may live in a child (the two-pane rows list)
	 * while this is called from its parent page -- accept any descendant, and
	 * scroll the window that actually scrolls (the nav window itself when it
	 * can), not a NoScrollbar parent. */
	bool inside = false;
	for (ImGuiWindow *q = g.NavWindow; q; q = q->ParentWindow) if (q == w) { inside = true; break; }
	if (!inside) return;
	ImGuiWindow *sw = g.NavWindow->ScrollMax.y > 0 ? g.NavWindow : w;
	const ImRect r = ImGui::WindowRectRelToAbs(g.NavWindow, g.NavWindow->NavRectRel[0]);
	const float m = ImGui::GetFrameHeightWithSpacing() * margin_rows, top = sw->InnerClipRect.Min.y, bot = sw->InnerClipRect.Max.y;
	if (r.Max.y + m > bot) ImGui::SetScrollY(sw, ImMin(sw->ScrollMax.y, sw->Scroll.y + (r.Max.y + m - bot)));
	else if (r.Min.y - m < top) ImGui::SetScrollY(sw, ImMax(0.0f, sw->Scroll.y - (top - (r.Min.y - m))));
}
/* (UI-03) the focus to the next control submitted, as SetKeyboardFocusHere() but without taking it: ImGui's own call
 * activates what it lands on, and a slider landed on that way opened for typing (B then only left the typing) */
inline void focus_next_item(void) {
	ImGuiContext &g = *GImGui;
	ImGui::SetNavWindow(g.CurrentWindow);
	ImGui::NavMoveRequestSubmit(ImGuiDir_None, ImGuiDir_Down, ImGuiNavMoveFlags_IsTabbing | ImGuiNavMoveFlags_FocusApi, ImGuiScrollFlags_KeepVisibleEdgeX | ImGuiScrollFlags_KeepVisibleEdgeY);
	g.NavTabbingDir = 1; g.NavTabbingCounter = 1;
}
/* (UI-03) down from the tabs enters the rows at their first control, whatever is in view (at the top of a list, before its
 * first item): ImGui's nearest-below rule took a page whose first control was out of view straight to the foot */
inline void tabs_down_enters(bool tab_had_focus) {
	if (tab_had_focus && (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, false) || ImGui::IsKeyPressed(ImGuiKey_DownArrow, false))) focus_next_item();
}
/* (UI-04) a slider: one stop for the pad, Cross opens it for editing -- left / right (the arrow keys) step it by a twentieth of
 * its range (a logarithmic one by 10 %), the game sees each step; Cross keeps the value, Circle (Esc) puts the old one
 * back. A mouse or a finger drags it as before. edit_done(): the frame an edit by the pad ended (kept or put back) -- the
 * launcher writes its file then, as at the end of a drag. */
inline bool g_edit_done = false;
inline bool edit_done(void) { return g_edit_done; }
inline bool slider_float(const char *label, float *v, float lo, float hi, const char *fmt = "%.3f", ImGuiSliderFlags fl = 0) {
	ImGuiContext &g = *GImGui;
	bool ch = false;
	const ImGuiID sid = ImGui::GetID(label), eid = sid ^ 0x5e6d0005u;
	bool ed = g_edit.id == eid;
	g_edit_done = false;
	if (ed && g.ActiveId != eid) {   /* Circle / Esc (or a click elsewhere): the old value back -- not when the mouse took the slider itself */
		if (g.ActiveId != sid && *v != g_edit.orig) { *v = g_edit.orig; ch = true; }
		g_edit.id = 0; ed = false; g_edit_done = true;
	}
	if (ed) {
		edit_keep();
		if (const int d = edit_step_pressed(false)) {
			float nv = (fl & ImGuiSliderFlags_Logarithmic) && *v > 0 ? *v * (d > 0 ? 1.1f : 1.0f / 1.1f) : *v + d * (hi - lo) / 20.0f;
			nv = nv < lo ? lo : nv > hi ? hi : nv;
			if (nv != *v) { *v = nv; ch = true; }
		}
		if (edit_ok_pressed()) { edit_end(); ed = false; g_edit_done = true; }
	}
	const float before = *v;
	const bool pad = nav_by_pad() || ed;
	/* v111: the value gets its own pill at the right end of the row, carved
	 * out of the slider's width -- centred on the track it sat under the
	 * knob (v110: Penajaman 2/5, Saturasi 92% half hidden). The pill width
	 * fits the widest of lo/hi/current so it never jumps while dragging. */
	const float em = ImGui::GetFontSize();
	char vb[64], vlo[64], vhi[64];
	snprintf(vb, sizeof vb, fmt, *v); snprintf(vlo, sizeof vlo, fmt, lo); snprintf(vhi, sizeof vhi, fmt, hi);
	float vw = ImGui::CalcTextSize(vb).x;
	vw = ImMax(vw, ImGui::CalcTextSize(vlo).x); vw = ImMax(vw, ImGui::CalcTextSize(vhi).x);
	const float box_w = ImClamp(vw + em * 1.15f, em * 2.7f, em * 5.2f), gap = em * 0.45f;
	{	const float avail = ImGui::GetContentRegionAvail().x;
		float total = avail;
		if (g.NextItemData.HasFlags & ImGuiNextItemDataFlags_HasWidth) {
			const float w = g.NextItemData.Width;
			total = w > 0 ? w : (w == -FLT_MIN ? avail : avail + w);
		}
		if (total > box_w + gap + em * 3.0f) ImGui::SetNextItemWidth(total - box_w - gap);
	}
	/* v115 (Nelliel screenshot 2026-12-17 19:24): with the skin plates
	 * registered, ImGui's own SliderGrab -- a wide rounded pill
	 * (GrabMinSize 2.2em, GrabRounding full) -- showed as an oval
	 * backing behind the round flower medallion. Make the grab
	 * transparent so only the round medallion knob remains; GrabMinSize
	 * itself is unchanged, so the touch target and value mapping are
	 * exactly as before. Without skin plates (launcher) the flat grab
	 * stays visible as the knob. */
	const bool skin_knob = skin_plate != nullptr;
	if (skin_knob) {
		const ImVec4 clear(0, 0, 0, 0);
		ImGui::PushStyleColor(ImGuiCol_SliderGrab, clear);
		ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, clear);
	}
	ch |= ImGui::SliderFloat(label, v, lo, hi, "", fl);   /* (value drawn in the pill, not on the track) */
	if (skin_knob) ImGui::PopStyleColor(2);
	snprintf(vb, sizeof vb, fmt, *v);
	{	/* v110 sakura slider: sheet track + medallion knob over the frame */
		const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
		ImDrawList *dl = ImGui::GetWindowDrawList();
		const float th = em * 0.78f, ty = (a.y + b.y - th) * 0.5f;
		{	float t = hi > lo ? (*v - lo) / (hi - lo) : 0;
			if (fl & ImGuiSliderFlags_Logarithmic) t = (lo > 0 && *v > 0) ? logf(*v / lo) / logf(hi / lo) : t;
			t = t < 0 ? 0 : t > 1 ? 1 : t;
			const float kh = em * 1.42f;
			const float kx = ImClamp(a.x + (b.x - a.x) * t, a.x + kh * 0.5f, b.x - kh * 0.5f);   /* knob fully inside the track */
			const bool track_drew = plate_draw(dl, PLATE_TRACK, ImVec2(a.x, ty), ImVec2(b.x, ty + th));
			const bool knob_drew = track_drew && plate_draw(dl, PLATE_KNOB, ImVec2(kx - kh * 0.5f, (a.y + b.y - kh) * 0.5f), ImVec2(kx + kh * 0.5f, (a.y + b.y + kh) * 0.5f));
			/* v115 fallback: skin registered but atlas failed -> the
			 * grab is transparent, so draw a plain round knob (never
			 * the old oval pill) to keep the value position visible. */
			if (skin_knob && !knob_drew)
				dl->AddCircleFilled(ImVec2(kx, (a.y + b.y) * 0.5f), em * 0.55f, u32(accent, ImGui::GetStyle().Alpha));
		}
		/* the value pill: dark plate, gold edge, cream text -- readable at
		 * every knob position, dimmed with the row when disabled */
		const float alpha = ImGui::GetStyle().Alpha;
		const ImVec2 p0(b.x + gap, a.y), p1(b.x + gap + box_w, b.y);
		dl->AddRectFilled(p0, p1, u32(ImVec4(0.10f, 0.07f, 0.045f, 0.94f), alpha), em * 0.32f);
		dl->AddRect(p0, p1, u32(accent, 0.75f * alpha), em * 0.32f, 0, 1.5f);
		const ImVec2 ts = ImGui::CalcTextSize(vb);
		dl->AddText(ImVec2((p0.x + p1.x - ts.x) * 0.5f, (p0.y + p1.y - ts.y) * 0.5f), u32(ImVec4(1.0f, 0.93f, 0.76f, 1), alpha), vb);
	}
	if (!ed && pad && g.ActiveId == sid && g.ActiveIdSource != ImGuiInputSource_Mouse) {   /* Cross (Enter) took it: an edit instead of ImGui's own */
		if (*v != before) { *v = before; ch = false; }
		g_edit.orig = before; edit_begin(eid); ed = true;
	}
	if (ed) { ImVec2 mx = ImGui::GetItemRectMax(); mx.x += gap + box_w; edit_frame(ImGui::GetItemRectMin(), mx); }
	if (ImGui::IsItemFocused() || ed) {
		g_value_focus_frame = ImGui::GetFrameCount();
		if (!ed && pad) sideways_stays();
	}
	return ch;
}
inline bool toggle(const char *id, bool *on) {   /* Off / On as a segmented pair (U12b: the catalog's words) */
	char a[64], b[64]; snprintf(a, sizeof a, "%s##%s", ui_tr("common.off"), id); snprintf(b, sizeof b, "%s##%s", ui_tr("common.on"), id);
	const char *const ls[2] = {a, b};
	int v = *on ? 1 : 0;
	if (!segmented(ls, 2, &v, true)) return false;
	*on = v != 0;
	return true;
}
/* v110 checkbox: sheet checked/empty plate + label; same hit/nav as Checkbox */
inline float checkbox_plate_width(const char *label) {
	const float em = ImGui::GetFontSize();
	return em * 1.25f + em * 0.35f + ImGui::CalcTextSize(label, nullptr, true).x;
}
inline bool checkbox_plate(const char *label, bool *on) {
	const float em = ImGui::GetFontSize(), box = em * 1.25f;
	const ImVec2 p = ImGui::GetCursorScreenPos();
	const ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true);
	const float w = box + em * 0.35f + ts.x, h = ImMax(box, ImGui::GetFrameHeight());
	const bool drew = plate_draw(ImGui::GetWindowDrawList(), *on ? PLATE_CHECK_ON : PLATE_CHECK_OFF,
	                             p, ImVec2(p.x + box, p.y + box));
	if (!drew) return ImGui::Checkbox(label, on);
	/* v114: AddText does NOT honour ImGui's ## id suffix (CalcTextSize
	 * with hide_after_double_hash did, so width was right but the drawn
	 * text was "CPU##hud_cpu" overlapping the next checkbox -- Nelliel
	 * screenshot 2026-12-17). Draw only up to the ##. */
	const char *vis_end = strstr(label, "##");
	ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + box + em * 0.35f, p.y + (h - ts.y) * 0.5f), u32(text), label, vis_end);
	const bool hit = ImGui::InvisibleButton(label, ImVec2(w, h));
	if (hit) *on = !*on;
	return hit;
}
inline void heading(const char *s, float size) { ImGui::PushFont(nullptr, size); ImGui::TextUnformatted(s); ImGui::PopFont(); }
inline void muted_wrapped(const char *s) { ImGui::PushStyleColor(ImGuiCol_Text, muted); ImGui::TextWrapped("%s", s); ImGui::PopStyleColor(); }
inline void dot(const ImVec4 &c) {   /* a status dot, centred on the text line */
	ImVec2 p = ImGui::GetCursorScreenPos(); float h = ImGui::GetTextLineHeight(), r = h * 0.22f;
	ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + r, p.y + h * 0.5f), r, u32(c));
	ImGui::Dummy(ImVec2(r * 2, h)); ImGui::SameLine(0, h * 0.35f);
}
inline void spinner(const ImVec4 &c) {
	ImVec2 p = ImGui::GetCursorScreenPos(); float h = ImGui::GetTextLineHeight(), r = h * 0.36f, t = (float)ImGui::GetTime() * 6.0f;
	ImDrawList *dl = ImGui::GetWindowDrawList();
	dl->PathArcTo(ImVec2(p.x + r, p.y + h * 0.5f), r, t, t + 4.4f, 20); dl->PathStroke(u32(c), 0, r * 0.32f);
	ImGui::Dummy(ImVec2(r * 2, h)); ImGui::SameLine(0, h * 0.4f);
}
inline void chip(const char *s, const ImVec4 &c) {   /* v110: small red plate label */
	ImVec2 p = ImGui::GetCursorScreenPos(), ts = ImGui::CalcTextSize(s); float px = ImGui::GetFontSize() * 0.85f, py = ImGui::GetFontSize() * 0.30f;   /* v111: plate ornament inset */
	if (!plate_draw(ImGui::GetWindowDrawList(), PLATE_QUIT, p, ImVec2(p.x + ts.x + px * 2, p.y + ts.y + py * 2)))
		ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + ts.x + px * 2, p.y + ts.y + py * 2), u32(c, 1.0f), ImGui::GetFontSize() * 0.28f);   /* v195 chip Jeda merah solid */
	ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + px, p.y + py), u32(ImVec4(1.0f, 0.93f, 0.76f, 1)), s);
	ImGui::Dummy(ImVec2(ts.x + px * 2, ts.y + py * 2));
}

/* settings rows: rows_begin, then per setting row(label, explanation) and its control(s), then rows_end.
 * (U10) two_pane: a wide window shows the rows left and the hovered row's help right (build_ui decides; the rows
 * then carry no inline explanation). help_label/help_text are what the right pane shows -- the page's first row's
 * help until a row is hovered or its control focused, then sticky. */
inline bool two_pane = false;
inline const char *help_label = nullptr, *help_text = nullptr;
inline const char *r_prev_label = nullptr, *r_prev_help = nullptr;
inline float r_y0 = 0, r_x0 = 0, r_x1 = 0;
inline void row_finish(void) {   /* the row above is complete: does it want the right pane? */
	if (!two_pane || !r_prev_label) return;
	/* v80: touch too -- a tap/drag on the control (hovered/active) updates the
	 * pane, not only mouse hover or pad focus. */
	if (ImGui::IsMouseHoveringRect(ImVec2(r_x0, r_y0), ImVec2(r_x1, ImGui::GetCursorScreenPos().y - ImGui::GetStyle().CellPadding.y))
	    || ImGui::IsItemHovered() || ImGui::IsItemActive() || ImGui::IsItemFocused()) {   /* (the last item is that row's control) */
		help_label = r_prev_label; help_text = r_prev_help;
	}
	r_prev_label = nullptr;
}
inline bool rows_begin(const char *id) {
	r_x0 = ImGui::GetCursorScreenPos().x; r_x1 = r_x0 + ImGui::GetContentRegionAvail().x;
	/* v111: roomier cells (label/help and control never touch the divider) */
	const float em = ImGui::GetFontSize();
	ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(em * 0.55f, em * 0.42f));
	if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX)) { ImGui::PopStyleVar(); return false; }
	/* v80 anti-clipping, v111 ratio: label ~43%, control ~57% -- the control
	 * column holds chevrons + plates / slider + value pill on one line. */
	const float avail = ImGui::GetContentRegionAvail().x;
	const float label_w = avail < 44 * em ? 0.80f : 0.90f;
	ImGui::TableSetupColumn("setting", ImGuiTableColumnFlags_WidthStretch, label_w);
	ImGui::TableSetupColumn("control", ImGuiTableColumnFlags_WidthStretch, 1.20f);
	return true;
}
inline void row(const char *label, const char *explanation = nullptr, const char *note = nullptr) {
	row_finish();   /* (U10) */
	ImGui::TableNextRow(0, ImGui::GetFrameHeight() + ImGui::GetStyle().CellPadding.y * 2);
	r_y0 = ImGui::GetCursorScreenPos().y;
	ImGui::TableNextColumn();
	ImGui::TextWrapped("%s", label);   /* Senran v49: a long label wraps in its column, never clips into the control */
	if (note && *note) {   /* (U7: a small muted mark -- "default", "next scene", "after restart") */
		/* v80: only beside the label when it fits the column, else on its own line */
		if (ImGui::CalcTextSize(label).x + ImGui::CalcTextSize(note).x * 0.82f + ImGui::GetFontSize() < ImGui::GetContentRegionAvail().x)
			ImGui::SameLine(0, ImGui::GetFontSize() * 0.35f);
		ImGui::PushFont(nullptr, ImGui::GetFontSize() * 0.82f);
		ImGui::PushStyleColor(ImGuiCol_Text, muted);
		ImGui::TextUnformatted(note);
		ImGui::PopStyleColor();
		ImGui::PopFont();
	}
	if (explanation && *explanation) {
		if (two_pane) { if (!help_label) { help_label = label; help_text = explanation; } }
		else { ImGui::PushFont(nullptr, ImGui::GetFontSize() * 0.90f); muted_wrapped(explanation); ImGui::PopFont(); }
	}
	ImGui::TableNextColumn();
	r_prev_label = label; r_prev_help = explanation;
}
inline void rows_end(void) { row_finish(); ImGui::EndTable(); ImGui::PopStyleVar(); }   /* (rows_begin's CellPadding) */
/* (U10) the right pane's content: the hovered row's label and its help */
inline void help_pane(void) {
	if (help_label) { ImGui::PushFont(nullptr, ImGui::GetFontSize() * 1.1f); ImGui::TextWrapped("%s", help_label); ImGui::PopFont(); ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.35f)); }
	if (help_text) { ImGui::PushStyleColor(ImGuiCol_Text, muted); ImGui::TextWrapped("%s", help_text); ImGui::PopStyleColor(); }
}

/* the logo, drawn (assets/brand/make.py has the same geometry as SVG). wordmark: "nativ" in lowercase monoline, the n
 * in the text colour and "ativ" (Vita, backwards) in amber, `height` px tall (its units: x -6..282, y 14..110), 3x as
 * wide; returns the width */
inline float wordmark(ImDrawList *dl, ImVec2 at, float height, ImU32 n = 0, ImU32 ativ = 0) {
	if (!n) n = u32(text);
	if (!ativ) ativ = u32(accent);
	const float s = height / 96.0f, w = 14 * s;
	auto P = [&](float x, float y) { return ImVec2(at.x + (x + 6) * s, at.y + (y - 14) * s); };
	auto cap = [&](float x, float y, ImU32 c) { dl->AddCircleFilled(P(x, y), w * 0.5f, c); };
	auto line = [&](float x0, float y0, float x1, float y1, ImU32 c) { dl->AddLine(P(x0, y0), P(x1, y1), c, w); cap(x0, y0, c); cap(x1, y1, c); };
	line(4, 46, 4, 100, n);                                                                  /* n */
	dl->PathLineTo(P(4, 72)); dl->PathBezierCubicCurveTo(P(4, 54), P(14, 46), P(26, 46)); dl->PathBezierCubicCurveTo(P(38, 46), P(48, 54), P(48, 72));
	dl->PathLineTo(P(48, 100)); dl->PathStroke(n, 0, w); cap(48, 100, n);
	dl->AddCircle(P(101, 73), 27 * s, ativ, 0, w); line(128, 46, 128, 100, ativ);            /* a */
	dl->PathLineTo(P(161, 24)); dl->PathLineTo(P(161, 84)); dl->PathBezierQuadraticCurveTo(P(161, 100), P(177, 100));   /* t */
	dl->PathStroke(ativ, 0, w); cap(161, 24, ativ); cap(177, 100, ativ); line(149, 46, 175, 46, ativ);
	line(203, 46, 203, 100, ativ); dl->AddCircleFilled(P(203, 25), 8.4f * s, ativ);         /* i */
	dl->PathLineTo(P(225, 46)); dl->PathLineTo(P(242, 92)); dl->PathBezierQuadraticCurveTo(P(247, 104), P(252, 92)); dl->PathLineTo(P(269, 46));   /* v */
	dl->PathStroke(ativ, 0, w); cap(225, 46, ativ); cap(269, 46, ativ);
	return 288 * s;
}
/* the Vita in outline, `width` px wide (its units 600 x 280): the screen filled `screen`; controls 0 none, 1 the
 * sticks as dots (small sizes), 2 d-pad left, face buttons right, the two sticks; returns the height */
inline float vita(ImDrawList *dl, ImVec2 at, float width, ImU32 line, ImU32 screen, float body_w = 14, int controls = 2) {
	const float s = width / 600.0f;
	auto P = [&](float x, float y) { return ImVec2(at.x + x * s, at.y + y * s); };
	dl->AddRectFilled(P(125, 41), P(475, 239), screen, 12 * s);
	dl->AddRect(P(8, 8), P(592, 272), line, 132 * s, 0, body_w * s);
	if (controls == 1) { dl->AddCircleFilled(P(70, 140), 22 * s, line); dl->AddCircleFilled(P(530, 140), 22 * s, line); }
	if (controls == 2) {
		const float k = 12 * s;
		dl->AddLine(P(50, 108), P(82, 108), line, k); dl->AddLine(P(66, 92), P(66, 124), line, k);
		for (ImVec2 c : {P(50, 108), P(82, 108), P(66, 92), P(66, 124)}) dl->AddCircleFilled(c, k * 0.5f, line);
		dl->AddCircle(P(74, 190), 14 * s, line, 0, 10 * s); dl->AddCircle(P(526, 190), 14 * s, line, 0, 10 * s);
		for (ImVec2 c : {P(534, 90), P(516, 108), P(552, 108), P(534, 126)}) dl->AddCircleFilled(c, 8 * s, line);
	}
	return 280 * s;
}
/* the wordmark as a layout item, `height` px tall, on the current line */
inline void wordmark_item(float height) {
	ImVec2 p = ImGui::GetCursorScreenPos();
	ImGui::Dummy(ImVec2(wordmark(ImGui::GetWindowDrawList(), p, height), height));
}
}   /* namespace ui */
#endif
