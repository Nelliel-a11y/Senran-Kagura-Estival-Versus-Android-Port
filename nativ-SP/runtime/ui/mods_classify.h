/* v185 hierarki MODS Nelliel: Umum/Karakter/Kostum/Lainnya.
 * Cermin ModStore.java classify(): satu mod satu grup atas,
 * Karakter satu karakter utama. Klasifikasi tampilan saja;
 * on/off (.off) dan prioritas global tidak berubah.
 * runtime_patch universal -> Umum; context_overlay body ->
 * Karakter; kostum saja -> Kostum; sinyal karakter ->
 * Karakter utama (>=6 karakter tanpa manifest -> Umum);
 * patch teks Ui/Text -> Umum; sisanya Lainnya. */
#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

enum ModsGroup {
	MODS_GROUP_UMUM = 0,
	MODS_GROUP_KARAKTER = 1,
	MODS_GROUP_KOSTUM = 2,
	MODS_GROUP_LAINNYA = 3,
};
struct ModsClassification {
	int group = MODS_GROUP_LAINNYA;
	int primary = -1;              /* Karakter: rumah; Kostum: label tunggal */
	std::vector<int> chars;        /* sinyal karakter, label sekunder */
};
static inline std::vector<std::string> mods_path_segments(const std::string &rel) {
	std::string p = rel;
	for (char &c : p) {
		if (c == '\\') c = '/';
		c = (char)tolower((unsigned char)c);
	}
	std::vector<std::string> seg;
	for (size_t a = 0;;) {
		size_t b = p.find('/', a);
		seg.push_back(p.substr(a, b == std::string::npos ? b : b - a));
		if (b == std::string::npos) break;
		a = b + 1;
	}
	return seg;
}
static inline int mods_prefixed_id(const std::string &sg, const char *pre) {
	size_t n = 0;
	while (pre[n]) n++;
	if (sg.compare(0, n, pre) || sg.size() < n + 2
	    || !isdigit((unsigned char)sg[n])
	    || !isdigit((unsigned char)sg[n + 1])
	    || (sg.size() > n + 2 && isdigit((unsigned char)sg[n + 2])))
		return -1;
	int id = (sg[n] - '0') * 10 + (sg[n + 1] - '0');
	return id < 25 ? id : -1;
}
static inline int mods_leading_id(const std::string &sg) {
	if (sg.size() < 3 || !isdigit((unsigned char)sg[0])
	    || !isdigit((unsigned char)sg[1]) || sg[2] != '_') return -1;
	int id = (sg[0] - '0') * 10 + (sg[1] - '0');
	return id < 25 ? id : -1;
}
/* Sinyal karakter kuat satu path (v126): playable pl/wpn/hr,
 * costume Uniform/Ninja/Swim NN_. FreeCos/act_pl bukan sinyal. */
static inline int mods_character_of_path(const std::string &rel) {
	auto seg = mods_path_segments(rel);
	for (size_t i = 0; i + 1 < seg.size(); i++) {
		if (seg[i] == "playable") {
			int id = mods_prefixed_id(seg[i + 1], "pl");
			if (id < 0) id = mods_prefixed_id(seg[i + 1], "wpn");
			if (id < 0) id = mods_prefixed_id(seg[i + 1], "hr");
			if (id >= 0) return id;
		}
		if (seg[i] == "costume" && i + 2 < seg.size()
		    && (seg[i + 1] == "uniform" || seg[i + 1] == "ninja"
		        || seg[i + 1] == "swim")) {
			int id = mods_leading_id(seg[i + 2]);
			if (id >= 0) return id;
		}
	}
	return -1;
}
static inline ModsClassification mods_classify(
		const std::vector<std::string> &paths, int manifest_char,
		bool runtime_patch, bool context_overlay) {
	ModsClassification out;
	int counts[25] = {};
	int costume = 0, playable = 0, text = 0, non_ui_data = 0;
	for (const std::string &rel : paths) {
		auto seg = mods_path_segments(rel);
		std::string p;
		for (size_t i = 0; i < seg.size(); i++) {
			if (i) p += '/';
			p += seg[i];
		}
		int id = mods_character_of_path(rel);
		if (id >= 0) counts[id]++;
		if (p == "mod.json" || p == ".senran-mod.json"
		    || p.rfind("runtime_patch/", 0) == 0) continue;
		auto pair = [&](const char *a, const char *b) {
			for (size_t i = 0; i + 1 < seg.size(); i++)
				if (seg[i] == a && seg[i + 1] == b) return true;
			return false;
		};
		auto has = [&](const char *a) {
			for (auto &x : seg) if (x == a) return true;
			return false;
		};
		bool is_costume = pair("model", "costume")
			|| pair("model", "accessory");
		bool is_playable = false;
		for (size_t i = 0; i + 1 < seg.size(); i++)
			if (seg[i] == "playable"
			    && (mods_prefixed_id(seg[i + 1], "pl") >= 0
			        || mods_prefixed_id(seg[i + 1], "wpn") >= 0
			        || mods_prefixed_id(seg[i + 1], "hr") >= 0))
				is_playable = true;
		if (is_costume) costume++;
		if (is_playable) playable++;
		if (pair("ui", "text")) text++;
		if (!has("ui") && !has("movie")) non_ui_data++;
	}
	int distinct = 0, strongest = -1;
	for (int i = 0; i < 25; i++) if (counts[i] > 0) {
		distinct++;
		if (strongest < 0 || counts[i] > counts[strongest]) strongest = i;
	}
	if (manifest_char >= 0 && manifest_char < 25) {
		out.chars = {manifest_char};
	} else {
		for (int i = 0; i < 25; i++)
			if (counts[i] > 0) out.chars.push_back(i);
	}
	int primary = manifest_char >= 0 && manifest_char < 25
		? manifest_char : strongest;
	if (runtime_patch) {
		out.group = MODS_GROUP_UMUM;
	} else if (context_overlay) {
		out.group = MODS_GROUP_KARAKTER;
		out.primary = primary >= 0 ? primary : 1;
	} else if (costume > 0 && playable == 0 && non_ui_data == costume) {
		out.group = MODS_GROUP_KOSTUM;
		out.primary = distinct == 1 || manifest_char >= 0 ? primary : -1;
	} else if (primary >= 0) {
		if (manifest_char < 0 && distinct >= 6) {
			out.group = MODS_GROUP_UMUM;
		} else {
			out.group = MODS_GROUP_KARAKTER;
			out.primary = primary;
		}
	} else if (text > 0 && non_ui_data == 0) {
		out.group = MODS_GROUP_UMUM;
	} else {
		out.group = MODS_GROUP_LAINNYA;
	}
	return out;
}
