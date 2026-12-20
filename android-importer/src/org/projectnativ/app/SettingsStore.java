/* Senran v47: lapisan baca/tulis bersama untuk setting in-game (tab Display/Game/
 * Controls/Performance/Help di overlay.cpp) dari tampilan awal launcher, sinkron
 * dua arah. Backend saja: UI launcher (SetupActivity) dan env NativActivity
 * diintegrasikan koordinator; lihat SETTINGS_SYNC.md di folder android-importer.
 *
 * Di mana setting in-game disimpan (runtime/core/settings.c + main.c):
 *   - File GAME   : <data>/settings.ini, data = getExternalFilesDir(null)
 *                   (fallback getFilesDir), cwd game (NATIV_DATA). Isi: opsi
 *                   khusus game (GAME_KEYS di bawah) + override per-game.
 *   - File SHARED : <filesDir>/settings.ini. Runtime memanggil
 *                   SDL_GetPrefPath("ProjectNativ","Nativ"), tetapi SDL Android
 *                   mengabaikan org/app dan mengembalikan getFilesDir()+"/"
 *                   (toolchain sdl-src filesystem/android/SDL_sysfilesystem.c),
 *                   jadi BUKAN subfolder ProjectNativ/Nativ di Android.
 *   - Format      : teks "key = value" per baris, komentar # / ; diabaikan
 *                   runtime. Key maks 31 char, value maks 95 char (buffer
 *                   settings.c key[32]/val[96]); save runtime menggabung
 *                   (merge) dengan isi disk dan menulis atomik .tmp+rename,
 *                   tetapi membuang komentar dan memotong di 200 baris/layer.
 *   - Baca        : file game menang atas shared, lalu default konsumen.
 *                   Env RECOMP_* tertentu menang atas keduanya (lihat
 *                   Def.envShadow) -- itu sebabnya beberapa row in-game saat
 *                   ini tidak berpengaruh selama env launcher/launch.txt
 *                   dipaksa; koordinator harus melonggarkan env itu (doc).
 *   - Tulis       : key shared -> file shared + override game-nya dihapus;
 *                   key game -> file game. Kelas ini meniru persis aturan itu.
 *   - Nilai kosong "key = " tetap dihitung ADA oleh runtime (settings_has),
 *                   beda dengan baris dihapus. Reset di sini menghapus baris;
 *                   konsumen memperlakukan keduanya sama kecuali has().
 *
 * Keamanan waktu: runtime membaca kedua file SEKALI di main() sebelum game
 * jalan dan tidak pernah membaca ulang. Jadi SEMUA tulisan launcher berlaku
 * mulai Main berikutnya, apa pun Timing-nya; Timing hanya menjelaskan kapan
 * perubahan DI DALAM game terasa. Jangan menulis mengharapkan efek live ke
 * proses :game yang sedang jalan: tulisan tidak akan terbaca, dan bila runtime
 * menyimpan key yang sama sesudahnya, nilai runtime yang menang (merge-nya
 * hanya menyelamatkan key yang tidak disentuh runtime). Launcher dan game
 * beda proses (manifest :game), jadi SharedPreferences tidak aman dipakai
 * sebagai lapisan bersama; file ini yang jadi sumber kebenaran bersama.
 *
 * Kelas ini tidak meng-cache: setiap get/set membaca ulang dari disk, jadi
 * perubahan in-game langsung terlihat launcher pada onResume berikutnya dan
 * sebaliknya. Semua operasi disinkronkan dan ditulis atomik (tmp+rename).
 */
package org.projectnativ.app;

import android.app.ActivityManager;
import android.content.Context;
import android.content.SharedPreferences;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

public final class SettingsStore {

    /* Kapan perubahan terasa bila diubah DI DALAM game. Dari launcher selalu
     * "Main berikutnya" (runtime baca sekali di main()). */
    public enum Timing {
        LIVE,        // dibaca tiap present/frame: terasa seketika in-game
        NEXT_SCENE,  // dibaca saat scene/sampler berikutnya
        MENU_CLOSE,  // cache di-reload saat menu ditutup (osb/pad/stick)
        RESTART      // dibaca sekali saat start: in-game pun minta restart
    }

    public enum Type { BOOL, INT, FLOAT, CHOICE, STRING }

    public enum Layer { GAME, SHARED, DEFAULT }

    /* Satu kontrol setting: key ini <-> kontrol launcher. choices untuk CHOICE,
     * min/max untuk INT/FLOAT (NaN = tanpa batas), envShadow = env/pref yang
     * saat ini menimpa key ini beserta syaratnya (null = tidak ditimpa). */
    public static final class Def {
        public final String key, tab, def, envShadow;
        public final Type type;
        public final Timing timing;
        public final String[] choices;
        public final double min, max;

        Def(String key, String tab, Type type, String def, Timing timing,
            String[] choices, double min, double max, String envShadow) {
            this.key = key; this.tab = tab; this.type = type; this.def = def;
            this.timing = timing; this.choices = choices;
            this.min = min; this.max = max; this.envShadow = envShadow;
        }
        public boolean gameKey() { return GAME_KEYS.contains(key); }
    }

    /* settings.c game_key(): hanya pernah di file game. */
    private static final Set<String> GAME_KEYS = new HashSet<>(Arrays.asList(
            "fov", "view_distance", "scenery_detail", "character_detail",
            "private_server", "net_redirect", "skip_mission_intros",
            "menu_hint_shown", "controller_layout", "cheats_on",
            "cheat_hp", "cheat_sp", "cheat_zeni", "miyabi_body_normal", "miyabi_body_transform"));

    /* Reset Help in-game (settings_default_keep) tidak pernah menyentuh ini. */
    private static final Set<String> RESET_KEEP = new HashSet<>(Arrays.asList(
            "open_psid", "online_id", "menu_hint_shown"));

    private static Def bool(String k, String tab, boolean d, Timing t, String env) {
        return new Def(k, tab, Type.BOOL, d ? "1" : "0", t, null, 0, 1, env);
    }
    private static Def integer(String k, String tab, int d, int lo, int hi, Timing t, String env) {
        return new Def(k, tab, Type.INT, Integer.toString(d), t, null, lo, hi, env);
    }
    private static Def flt(String k, String tab, String d, double lo, double hi, Timing t, String env) {
        return new Def(k, tab, Type.FLOAT, d, t, null, lo, hi, env);
    }
    private static Def choice(String k, String tab, String d, Timing t, String env, String... c) {
        return new Def(k, tab, Type.CHOICE, d, t, c, Double.NaN, Double.NaN, env);
    }
    private static Def str(String k, String tab, String d, Timing t, String env) {
        return new Def(k, tab, Type.STRING, d, t, null, Double.NaN, Double.NaN, env);
    }

    /* Katalog lengkap row yang BENAR-BENAR tampil untuk Senran Android
     * (overlay.cpp page_display/game/controls/performance/help; row bersyarat
     * yang pack Senran tidak penuhi -- full_res_world, ssao, fsr, fov dkk,
     * online, cheats -- ditandai tab-nya tetap, lihat SETTINGS_SYNC.md).
     * Default = setting_defaults.h + konsumennya (anisotropy Android = 1). */
    public static final List<Def> CATALOG = Collections.unmodifiableList(Arrays.asList(
        // ---- Display ----
        flt("render_scale", "Display", "1", 1, 6, Timing.NEXT_SCENE,
            "RECOMP_RENDER_SCALE dari pref senran/render hanya default awal; nilai tersimpan ini menang kecuali preset Maksimal/Vita3K-like memaksa 2"),
        integer("render_scale_mode", "Display", 0, 0, 1, Timing.NEXT_SCENE,
            "RECOMP_MIXED_2D dari pref render hanya default awal; nilai tersimpan ini menang"),
        flt("effect_scale", "Display", "1", 0.5, 1, Timing.LIVE,
            "v81 legacy, tersembunyi: sejak v112 digantikan effects_mode; nilai tersimpan <1 dimigrasi sekali ke effects_mode=1 oleh NativActivity"),
        integer("effects_mode", "Display", 0, 0, 2, Timing.LIVE,
            "v112: 0 Penuh/Full, 1 Dikurangi/Reduced (layer kandidat 0,5x + separuh draw efek kecil), 2 Mati/Off (draw efek transparan dites kedalaman dilewati; UI/2D/dialog/HUD tetap). RECOMP_EFFECTS_MODE preset Maksimal/Vita3K-like memaksa 0 tanpa menimpa pilihan tersimpan"),
        integer("shadow_mode", "Display", 0, 0, 2, Timing.LIVE,
            "v112: 0 Asli/Native, 1 Setengah/Half (pass bayangan tiap dua frame), 2 Mati/Off (bind putih + pass bayangan dilewati). RECOMP_SHADOW_MODE preset Maksimal/Vita3K-like memaksa 0 tanpa menimpa pilihan tersimpan"),
        integer("sub3d_scale", "Display", 0, 0, 2, Timing.LIVE,
            "v116 prototipe sub-1x: 0 mati (1x), 1 = 3D 0,75x (720x408, pilihan Lowest), 2 = 3D 0,5x (480x272); UI/HUD/tulisan tetap skala render (1x di Lowest), jalan di render 1x/1,5x/2x (v117 fix gate stride 1024), movie/menu/scene ringan tidak disentuh. RECOMP_SUB3D_SCALE preset Maksimal/Vita3K-like memaksa 0 tanpa menimpa pilihan tersimpan"),
        bool("lean_present", "Display", false, Timing.LIVE,
            "v81: present ramping melewati CAS/Smart Enhance/sharpen; FXAA pilihan post_aa tetap jalan, nilai sharpen/Smart Enhance tersimpan tidak dihapus"),
        bool("post_fast", "Display", false, Timing.LIVE,
            "v84: CAS/Smart Enhance di resolusi render lalu upscale bilinear; GPU lebih ringan, gambar sedikit lebih lembut. Default mati = gambar v83, Maksimal tidak memaksanya"),
        bool("mapped_cache", "Performance", false, Timing.LIVE,
            "v99 tahap 1 eksperimental: cache persisten index buffer bersih (budget 8 MiB, hash isi) menggantikan salin/upload ring tiap frame; mati = jalur v98, gambar sama, Maksimal tidak mengubahnya"),
        bool("present_pacing", "Display", true, Timing.LIVE,
            "v84: anti-flicker mailbox, tidak submit dua present dalam satu refresh; frame terbaru tetap menang. Default nyala, matikan untuk A/B perilaku v83"),
        choice("framegen", "Performance", "0", Timing.LIVE,
            "v90: pengali framegen x100: 150=1,5x (30->45), 200=2x (30->60, Native45->90, Native60->120 disubmit; panel membatasi tampilan). Nilai lama 1 = 200 hanya di base 30. Kombinasi tidak valid tetap tersimpan tapi tidak aktif. Mengikuti setting in-game di semua preset termasuk 2x; default mati",
            "0", "150", "200"),
        choice("aspect", "Display", "fit", Timing.LIVE, null, "fit", "stretch", "fill"),
        choice("aspect_ratio", "Display", "native", Timing.RESTART,
            "RECOMP_ASPECT=window saat pref senran/aspect=fullscreen menang; kamera dibaca saat konstruktor, ganti = Main berikutnya",
            "native", "16:10", "3:2", "21:9", "32:9", "window"),
        choice("hud_layout", "Display", "frame", Timing.LIVE, null, "frame", "edges", "16:9", "stretch"),
        bool("fullscreen", "Display", false, Timing.RESTART,
            "Android landscape fullscreen dari manifest/SDL; jangan tampilkan di launcher"),
        choice("present_mode", "Display", "", Timing.RESTART,
            "RECOMP_PRESENT_MODE=mailbox di launch.txt selalu menang; row in-game saat ini mati",
            "", "vsync", "mailbox", "immediate"),
        integer("post_aa", "Display", 1, 0, 2, Timing.LIVE,
            "RECOMP_POST_AA pada preset Performa/Maksimal/Vita3K-like menang; Seimbang/Lowest: nilai ini yang berlaku (Lowest v97 menulis 0 = FXAA mati sekali saat dipilih)"),
        flt("sharpen", "Display", "0.35", 0, 1, Timing.LIVE,
            "nilai tersimpan menang atas RECOMP_SHARPEN, kecuali preset Maksimal (RECOMP_SHARPEN_FORCE=1); slider in-game 0-5 = 0/0.18/0.35/0.55/0.75/1"),
        bool("smart_enhance", "Display", false, Timing.LIVE, null),
        integer("smart_mode", "Display", 0, 0, 3, Timing.LIVE,
            "0 Standar/1 Vivid/2 Sinematik menulis empat slider smart_*; sentuh slider = 3 Kustom (lihat applySmartMode)"),
        flt("smart_sat", "Display", "100", 0, 200, Timing.LIVE, null),
        flt("smart_sharp", "Display", "100", 0, 200, Timing.LIVE, null),
        flt("smart_contrast", "Display", "100", 50, 150, Timing.LIVE, null),
        flt("smart_bright", "Display", "0", -50, 50, Timing.LIVE, null),
        integer("anisotropy", "Display", 1, 1, 16, Timing.NEXT_SCENE,
            "nilai tersimpan berlaku; preset Maksimal memaksa 16, Vita3K-like memaksa 1. Nilai sah 1/2/4/8/16"),
        integer("shadow_filter", "Display", 1, 0, 2, Timing.NEXT_SCENE,
            "legacy kelembutan tepi bayangan, tersembunyi sejak v112 (digantikan shadow_mode); nilai tersimpan dipertahankan, preset pemaksa tetap menulis filter asli 0"),
        integer("texture_budget_mb", "Performance", 512, 160, 512, Timing.RESTART,
            "v156 baseline: default balik 512 MB (v146 256 tersangka tekstur sering dibuang/dimuat ulang); Lowest tetap menulis 256 untuk HP RAM kecil. Diterjemahkan NativActivity ke RECOMP_GPU_TEX_BUDGET_MB tiap Main; berlaku Main berikutnya"),
        integer("thread_mode", "Performance", 0, 0, 3, Timing.RESTART,
            "v112: 0 Normal (default), 1 mode 2 inti besar, 2 Normal+audio stabil, 3 Dinamis penuh termasuk tepat 2 inti besar (monitor thread movable tersibuk, evict thread ringan ke inti kecil, audio CRI/Cubeb nice -16 best-effort, aq/render/window dilindungi); berlaku Main berikutnya"),
        // ---- Game ----
        integer("frame_rate", "Game", 30, 30, 60, Timing.LIVE,
            "v90: 30 stabil default; 45 = Native 45 eksperimental (host pacing 22,2 ms, pulldown 3:2 di panel 60 Hz); 60 = Native 60 eksperimental (guest sampai 60 frame unik/detik). Movie/video fallback 30. Framegen bisa digabung (45->90, 60->120). Rekomendasi render 1x/1,5x. Bukan game_key, jadi file shared"),
        choice("game_lang", "Game", "auto", Timing.RESTART,
            "bahasa sistem Vita yang dilihat game; BEDA dari patch Bahasa Indonesia launcher (senran/language_id) dan menu_lang",
            "auto", "en_us", "en_gb", "de", "fr", "es", "it", "nl", "pt", "pt_br",
            "pl", "fi", "sv", "da", "no", "tr", "ru", "ja", "ko", "zh_hans", "zh_hant"),
        flt("volume", "Game", "1", 0, 1, Timing.LIVE, null),
        integer("audio_backend", "Game", 1, 0, 1, Timing.RESTART,
            "v102: 0 SDL (fallback v6), 1 Cubeb callback ring tanpa silence top-up/banking; berlaku Main berikutnya"),
        integer("audio_latency", "Game", 1, 0, 2, Timing.RESTART,
            "v103: latensi Cubeb 0 Rendah 20/60 ms (bentuk v102), 1 Seimbang 40/90 (default), 2 Stabil 40/120 (Reset ke Lowest menulis 2); berlaku Main berikutnya"),
        integer("controller_layout", "Game", 0, 0, 2, Timing.RESTART,
            "hanya tampil in-game bila game pernah menanyakan layout PS TV; file game"),
        bool("cheat_hp", "Game", false, Timing.LIVE,
            "v113 cheat bawaan PCSE00787 1.00: HP pemain diisi penuh tiap frame selama hidup; default mati; file game; dicatat di log"),
        bool("cheat_sp", "Game", false, Timing.LIVE,
            "v113 cheat bawaan PCSE00787 1.00: scroll ninja gauge pemain ditahan penuh; default mati; file game; dicatat di log"),
        bool("cheat_zeni", "Game", false, Timing.LIVE,
            "v113 cheat bawaan PCSE00787 1.00: zeni ditahan 9.999.999 di memori, game sendiri yang menyimpan; default mati; file game; dicatat di log"),
        bool("miyabi_body_normal", "Game", false, Timing.LIVE,
            "v122 badan Normal mod Miyabi (Uniform/FreeCos): 0 Ikaruga asli + kepala/pedang Miyabi (default), 1 badan Miyabi; file game; berlaku load misi berikutnya; dressing selalu costume+weapon asli"),
        bool("miyabi_body_transform", "Game", true, Timing.LIVE,
            "v122 badan Transform mod Miyabi (Ninja): 1 Miyabi (default), 0 Ikaruga asli + kepala/pedang Miyabi; file game; berlaku load misi berikutnya"),
        // ---- Controls (Android: touch-first, tanpa keyboard/mouse) ----
        choice("osb", "Controls", "auto", Timing.MENU_CLOSE, null, "auto", "on", "off"),
        flt("osb_size", "Controls", "1", 0.75, 1.5, Timing.MENU_CLOSE, null),
        flt("osb_alpha", "Controls", "0.5", 0.05, 1, Timing.MENU_CLOSE, null),
        choice("osb_layout_preset", "Controls", "standard", Timing.MENU_CLOSE,
            "hanya untuk mode Emulator; Macro/Mobile memakai layout-nya sendiri",
            "standard", "compact", "wide"),
        choice("osb_touch_mode", "Controls", "mobile", Timing.MENU_CLOSE, null,
            "emulator", "macro", "mobile"),
        bool("osb_mobile_dpad", "Controls", true, Timing.MENU_CLOSE, null),
        bool("osb_edit", "Controls", false, Timing.MENU_CLOSE,
            "mode edit drag tombol; dari launcher cukup tampilkan, jangan paksa nyala"),
        bool("vita_touch", "Controls", true, Timing.MENU_CLOSE, null),
        bool("osb_vibrate", "Controls", false, Timing.MENU_CLOSE, null),
        flt("stick_l_sens", "Controls", "1", 0.5, 2, Timing.MENU_CLOSE, null),
        flt("stick_l_dead", "Controls", "0", 0, 0.5, Timing.MENU_CLOSE,
            "v84: deadzone radial analog kiri 0-50% (default 0% = perilaku lama), controller fisik + analog sentuh, di-rescale di luar deadzone jadi defleksi penuh tetap maksimum"),
        flt("stick_r_sens", "Controls", "1", 0.5, 2, Timing.MENU_CLOSE, null),
        flt("stick_r_dead", "Controls", "0", 0, 0.5, Timing.MENU_CLOSE,
            "v84: deadzone radial analog kanan 0-50% (default 0% = perilaku lama), controller fisik + analog sentuh, di-rescale di luar deadzone jadi defleksi penuh tetap maksimum; tidak mengubah geser kamera Macro/Mobile"),
        integer("camera_sens", "Controls", 100, 25, 300, Timing.MENU_CLOSE,
            "v83/v108: sensitivitas geser kamera semua mode sentuh (25-300%, default 100% = perilaku lama); tidak mengubah analog kanan fisik, mouse, gyro, posisi/ukuran/opacity tombol, atau makro"),
        choice("camera_area", "Controls", "full", Timing.MENU_CLOSE,
            "v108: full = geser kamera di mana pun yang bebas di layar penuh (default, semua mode sentuh, tombol/menu + joystick kiri Mobile tetap prioritas, ketukan singkat = Vita touchscreen); right = area kotak lama sisi kanan saja. Key kotak kustom v51 osb_*_camera tersimpan tidak dihapus, tidak lagi dipakai routing",
            "full", "right"),
        choice("analog_follow", "Controls", "fixed", Timing.MENU_CLOSE,
            "v109 batas pindah dasar analog melayang, terpisah dari deadzone stick: fixed = tetap di titik sentuh (v108), radius = mengikuti dalam radius terbatas, free = bebas mengikuti jari",
            "fixed", "radius", "free"),
        integer("macro_step_delay_ms", "Controls", 300, 0, 1000, Timing.MENU_CLOSE,
            "v123 delay langkah macro bawaan (ms): Frantic menekan R dulu lalu Triangle sesudah delay ini, Aerial R dulu lalu Circle; bawaan 300 (0,3 dtk), 0 = bersamaan seperti dulu; ketukan singkat tetap menyelesaikan dua langkah; macro kustom tidak berubah; layout/label/posisi tersimpan tidak disentuh"),
        str("pad_device", "Controls", "", Timing.MENU_CLOSE,
            "nama device SDL; kosong = otomatis. Dari launcher hanya aman sebagai teks bebas"),
        choice("shoulder_buttons", "Controls", "triggers", Timing.MENU_CLOSE, null,
            "triggers", "bumpers"),
        flt("touch_cursor_speed", "Controls", "1", 0.25, 3, Timing.LIVE, null),
        bool("gyro", "Controls", true, Timing.LIVE, null),
        choice("gyro_pose", "Controls", "upright", Timing.LIVE, null, "upright", "flat"),
        flt("gyro_sens", "Controls", "1", 0.25, 3, Timing.LIVE, null),
        choice("camera", "Controls", "light", Timing.LIVE, null, "light", "webcam", "dark"),
        str("camera_device", "Controls", "", Timing.LIVE, "hanya relevan camera=webcam"),
        // ---- Performance ----
        bool("hud_display", "Performance", false, Timing.LIVE,
            "nilai tersimpan menang atas pref senran/hud (RECOMP_OSD/RECOMP_HUD_GAMEHUB hanya default awal); selalu tulis berpasangan dengan osd (setHudDisplay)"),
        integer("osd", "Performance", 0, 0, 2, Timing.LIVE,
            "pasangan hud_display: 2 nyala / 0 mati; jangan edit sendiri"),
        bool("hud_cpu", "Performance", true, Timing.LIVE, null),
        bool("hud_gpu", "Performance", true, Timing.LIVE, null),
        bool("hud_power", "Performance", true, Timing.LIVE, null),
        bool("hud_fps", "Performance", true, Timing.LIVE, null),
        bool("hud_graph", "Performance", true, Timing.LIVE, null),
        bool("hud_ram", "Performance", true, Timing.LIVE, null),
        bool("hud_tmp", "Performance", true, Timing.LIVE, null),
        integer("hud_perf_layout", "Performance", 0, 0, 1, Timing.LIVE,
            "0 vertikal / 1 horizontal; BEDA dari hud_layout (HUD game)"),
        flt("hud_x", "Performance", "0", 0, 1, Timing.LIVE, "posisi panel, fraksi perjalanan layar"),
        flt("hud_y", "Performance", "0", 0, 1, Timing.LIVE, "posisi panel, fraksi perjalanan layar"),
        flt("hud_scale_w", "Performance", "1", 0.5, 2, Timing.LIVE, "panjang panel HUD (horizontal), 0.5-2x; minimum lebar konten"),
        flt("hud_scale_h", "Performance", "1", 0.5, 2, Timing.LIVE, "lebar panel HUD (vertikal/ukuran teks), 0.5-2x"),
        flt("hud_opacity", "Performance", "1", 0.2, 1, Timing.LIVE,
            "v81: kepekatan teks/grafik HUD performa saja (0.2-1), tidak mengubah tombol sentuh dan tidak memaksa opacity background"),
        bool("hud_background", "Performance", false, Timing.LIVE,
            "v81: panel hitam ringkas pas isi di belakang HUD performa; mati = transparan seperti v80"),
        flt("hud_bg_opacity", "Performance", "0.65", 0, 1, Timing.LIVE,
            "v81: kepekatan panel hitam HUD saja (0-1), terpisah dari hud_opacity teks/grafik"),
        bool("perf_log", "Performance", false, Timing.LIVE, null),
        bool("shader_prep", "Performance", true, Timing.RESTART,
            "v109 shader prewarm: shader/pipeline dikenal disiapkan saat masuk dari cache persisten dengan progres, yang baru ditambah asinkron + dicatat; antrean dibatasi di perangkat 4 GB; berlaku Main berikutnya"),
        bool("diag_hitch", "Performance", false, Timing.RESTART,
            "v107 diagnostik opt-in default mati: hitch log frame >25 ms + waitstats ke session.log/Upload log; sesi lebih berat, FPS tidak bisa A/B; berlaku Main berikutnya"),
        // ---- Help ----
        choice("menu_lang", "Help", "auto", Timing.LIVE,
            "bahasa menu overlay saja (auto/en/id/de); key sama dengan pilihan Bahasa di menu dalam game, "
            + "terpisah dari patch Bahasa Indonesia game (senran/language_id); dari launcher berlaku Main berikutnya",
            "auto", "en", "id", "de")
    ));

    private static final Map<String, Def> BY_KEY = new HashMap<>();
    static { for (Def d : CATALOG) BY_KEY.put(d.key, d); }

    /* Key berpola (per mode kontrol / per tombol), semua file shared,
     * Timing.MENU_CLOSE kecuali dicatat: osb_pos_<mode>_<ctrl>="x,y" fraksi
     * jendela, osb_scale_<mode>_<ctrl>=0.5..2, osb_alpha_<mode>_<ctrl>=0.05..1
     * (pengali osb_alpha global, v49), osb_label_<mode>_<ctrl>=teks
     * (kosong = label bawaan), osb_macro_<mode>_custom0..7=bit Vita hex
     * (mask 0xF3F9, kosong = slot mati), pad_bind_<vita>=nama tombol pad /
     * "none" / kosong=bawaan. Mode: emulator|macro|mobile. Ctrl: OSB_CTRLS. */
    public static final String[] OSB_MODES = {"emulator", "macro", "mobile"};
    public static final String[] OSB_CTRLS = {
        "dpad", "triangle", "circle", "cross", "square", "l", "r", "select",
        "start", "lstick", "rstick", "menu", "lockon", "limit", "na1", "na2",
        "na3", "custom0", "custom1", "custom2", "custom3", "custom4",
        "custom5", "custom6", "custom7", "aerial", "frantic"};  // v86 Aerial R+Circle, v107 Frantic R+Triangle (Macro/Mobile); camera tetap di luar (bisect v57)
    public static final String[] PAD_BINDS = {
        "pad_bind_cross", "pad_bind_circle", "pad_bind_square",
        "pad_bind_triangle", "pad_bind_start", "pad_bind_select",
        "pad_bind_up", "pad_bind_down", "pad_bind_left", "pad_bind_right",
        "pad_bind_l3", "pad_bind_r3", "pad_bind_l", "pad_bind_r",
        "pad_bind_l2", "pad_bind_r2", "pad_bind_ps"};

    public static Def def(String key) { return BY_KEY.get(key); }
    public static List<Def> byTab(String tab) {
        List<Def> out = new ArrayList<>();
        for (Def d : CATALOG) if (d.tab.equals(tab)) out.add(d);
        return out;
    }

    private final File gameFile, sharedFile;
    private static final Object LOCK = new Object();

    public SettingsStore(Context context) {
        File ext = context.getExternalFilesDir(null);
        File data = ext != null ? ext : context.getFilesDir();
        gameFile = new File(data, "settings.ini");
        sharedFile = new File(context.getFilesDir(), "settings.ini");
    }

    /* Untuk uji host / koordinator: path eksplisit. */
    public SettingsStore(File gameFile, File sharedFile) {
        this.gameFile = gameFile;
        this.sharedFile = sharedFile;
    }

    public File gameFile() { return gameFile; }
    public File sharedFile() { return sharedFile; }
    /* Fallback ext null: kedua layer file yang sama, tulis sekali saja. */
    public boolean sameFile() {
        try { return gameFile.getCanonicalPath().equals(sharedFile.getCanonicalPath()); }
        catch (IOException e) { return gameFile.equals(sharedFile); }
    }

    // ---------- baca ----------
    private static LinkedHashMap<String, String> parse(File f) {
        LinkedHashMap<String, String> out = new LinkedHashMap<>();
        if (!f.isFile()) return out;
        try {
            for (String line : Files.readAllLines(f.toPath(), StandardCharsets.UTF_8)) {
                String s = line.trim();
                if (s.isEmpty() || s.startsWith("#") || s.startsWith(";")) continue;
                int eq = s.indexOf('=');
                if (eq <= 0) continue;
                out.put(s.substring(0, eq).trim(), s.substring(eq + 1).trim());
            }
        } catch (IOException ignored) { /* file rusak/tak terbaca = kosong, seperti runtime */ }
        return out;
    }

    /* Nilai efektif: game > shared > default katalog (null bila tak dikenal
     * dan tak ada di file). Baca ulang disk tiap panggilan: sinkron dua arah. */
    public String get(String key) {
        synchronized (LOCK) {
            Map<String, String> g = parse(gameFile);
            if (g.containsKey(key)) return g.get(key);
            if (!sameFile()) {
                Map<String, String> s = parse(sharedFile);
                if (s.containsKey(key)) return s.get(key);
            }
            Def d = BY_KEY.get(key);
            return d != null ? d.def : null;
        }
    }

    public Layer source(String key) {
        synchronized (LOCK) {
            if (parse(gameFile).containsKey(key)) return Layer.GAME;
            if (!sameFile() && parse(sharedFile).containsKey(key)) return Layer.SHARED;
            return Layer.DEFAULT;
        }
    }

    public boolean has(String key) { return source(key) != Layer.DEFAULT; }

    public int getInt(String key, int fallback) {
        String v = get(key);
        try { return v == null || v.isEmpty() ? fallback : Integer.parseInt(v.trim()); }
        catch (NumberFormatException e) { return fallback; }
    }
    public double getFloat(String key, double fallback) {
        String v = get(key);
        try { return v == null || v.isEmpty() ? fallback : Double.parseDouble(v.trim()); }
        catch (NumberFormatException e) { return fallback; }
    }
    public boolean getBool(String key, boolean fallback) {
        String v = get(key);
        return v == null || v.isEmpty() ? fallback : !"0".equals(v.trim());
    }

    /* Semua nilai efektif yang ada di file (untuk refresh UI / deteksi ubah). */
    public Map<String, String> snapshot() {
        synchronized (LOCK) {
            LinkedHashMap<String, String> out = new LinkedHashMap<>();
            if (!sameFile()) out.putAll(parse(sharedFile));
            out.putAll(parse(gameFile));
            return out;
        }
    }

    // ---------- tulis ----------
    private static void checkKeyValue(String key, String value) {
        if (key == null || key.isEmpty() || key.length() > 31
                || key.indexOf('=') >= 0 || key.indexOf('\n') >= 0 || key.indexOf(' ') >= 0)
            throw new IllegalArgumentException("key tidak sah: " + key);
        if (value != null && (value.length() > 95 || value.indexOf('\n') >= 0
                || value.indexOf('\r') >= 0))
            throw new IllegalArgumentException("value tidak sah untuk " + key);
    }

    /* Validasi terhadap katalog; key berpola/tak dikenal lolos apa adanya
     * (tetap kena checkKeyValue). Return nilai ternormalisasi. */
    public static String validate(String key, String value) {
        checkKeyValue(key, value);
        if (value == null) return null;
        Def d = BY_KEY.get(key);
        if (d == null) return value;
        switch (d.type) {
            case BOOL:
                if (!"0".equals(value) && !"1".equals(value))
                    throw new IllegalArgumentException(key + " harus 0/1: " + value);
                return value;
            case INT: {
                double v = parseNum(key, value);
                if (v != Math.rint(v)) throw new IllegalArgumentException(key + " harus bulat: " + value);
                return Integer.toString((int) clamp(v, d.min, d.max));
            }
            case FLOAT:
                return formatFloat(clamp(parseNum(key, value), d.min, d.max));
            case CHOICE:
                for (String c : d.choices) if (c.equals(value)) return value;
                throw new IllegalArgumentException(key + " pilihan tidak sah: " + value);
            default:
                return value;
        }
    }

    private static double parseNum(String key, String value) {
        try { return Double.parseDouble(value.trim()); }
        catch (NumberFormatException e) {
            throw new IllegalArgumentException(key + " bukan angka: " + value);
        }
    }
    private static double clamp(double v, double lo, double hi) {
        if (!Double.isNaN(lo) && v < lo) return lo;
        if (!Double.isNaN(hi) && v > hi) return hi;
        return v;
    }
    /* Seperti %g runtime: 1, 1.5, 0.35 -- tanpa ekor nol. */
    public static String formatFloat(double v) {
        if (v == Math.rint(v) && Math.abs(v) < 1e15) return Long.toString((long) v);
        String s = String.format(java.util.Locale.US, "%.6g", v);
        if (s.contains(".") && !s.contains("e") && !s.contains("E"))
            s = s.replaceAll("0+$", "").replaceAll("\\.$", "");
        return s;
    }

    /* Tulis satu file: pertahankan baris/komentar/urutan yang tak disentuh,
     * ganti/hapus key yang diminta (value null = hapus baris), tambah key
     * baru di akhir. Atomik tmp+rename seperti settings.c. */
    private static void writeLayer(File file, Map<String, String> changes) throws IOException {
        List<String> lines = new ArrayList<>();
        if (file.isFile())
            lines.addAll(Files.readAllLines(file.toPath(), StandardCharsets.UTF_8));
        Set<String> done = new HashSet<>();
        List<String> out = new ArrayList<>();
        for (String line : lines) {
            String s = line.trim();
            int eq = s.indexOf('=');
            String k = eq > 0 && !s.startsWith("#") && !s.startsWith(";")
                    ? s.substring(0, eq).trim() : null;
            if (k != null && changes.containsKey(k)) {
                if (done.add(k) && changes.get(k) != null)
                    out.add(k + " = " + changes.get(k));
                continue; // duplikat lama dibuang; runtime pun last-wins
            }
            out.add(line);
        }
        for (Map.Entry<String, String> e : changes.entrySet())
            if (!done.contains(e.getKey()) && e.getValue() != null)
                out.add(e.getKey() + " = " + e.getValue());
        File dir = file.getAbsoluteFile().getParentFile();
        if (dir != null && !dir.isDirectory() && !dir.mkdirs())
            throw new IOException("tidak bisa membuat " + dir);
        File tmp = new File(file.getPath() + ".tmp");
        try (FileOutputStream fos = new FileOutputStream(tmp)) {
            fos.write((String.join("\n", out) + "\n").getBytes(StandardCharsets.UTF_8));
            fos.getFD().sync();
        }
        try {
            Files.move(tmp.toPath(), file.toPath(),
                    java.nio.file.StandardCopyOption.ATOMIC_MOVE,
                    java.nio.file.StandardCopyOption.REPLACE_EXISTING);
        } catch (IOException atomicFailed) {
            Files.move(tmp.toPath(), file.toPath(),
                    java.nio.file.StandardCopyOption.REPLACE_EXISTING);
        }
    }

    /* Inti tulis, meniru settings_set_str: key game -> file game; key shared
     * -> file shared dan override game-nya dihapus. value null = hapus key
     * dari kedua layer (kembali ke default). Satu batch = satu tulis/layer. */
    public void apply(Map<String, String> changes) throws IOException {
        /* v90: frame_rate dan framegen TIDAK lagi saling eksklusif
         * (45->90, 60->120). Kombinasi tidak valid (45+150, 60+150, legacy
         * 1 di 45/60) tetap tersimpan apa adanya; runtime membuatnya tidak
         * aktif dan UI melabelinya -- tidak pernah ditulis ulang diam-diam. */
        Map<String, String> normalized = new LinkedHashMap<>(changes);
        changes = normalized;
        Map<String, String> game = new LinkedHashMap<>(), shared = new LinkedHashMap<>();
        for (Map.Entry<String, String> e : changes.entrySet()) {
            String v = validate(e.getKey(), e.getValue());
            if (GAME_KEYS.contains(e.getKey()) || sameFile()) {
                game.put(e.getKey(), v);
            } else {
                shared.put(e.getKey(), v);
                game.put(e.getKey(), null); // drop override, seperti runtime
            }
        }
        synchronized (LOCK) {
            if (!shared.isEmpty()) writeLayer(sharedFile, shared);
            if (!game.isEmpty()) writeLayer(gameFile, game);
        }
    }

    public void set(String key, String value) throws IOException {
        Map<String, String> m = new LinkedHashMap<>();
        m.put(key, value);
        apply(m);
    }
    public void setInt(String key, int v) throws IOException { set(key, Integer.toString(v)); }
    public void setBool(String key, boolean v) throws IOException { set(key, v ? "1" : "0"); }
    public void setFloat(String key, double v) throws IOException { set(key, formatFloat(v)); }
    /* Hapus baris dari kedua layer: kembali ke default konsumen. */
    public void remove(String key) throws IOException { set(key, null); }

    /* Pasangan yang in-game selalu tulis bersama. */
    public void setHudDisplay(boolean on) throws IOException {
        Map<String, String> m = new LinkedHashMap<>();
        m.put("hud_display", on ? "1" : "0");
        m.put("osd", on ? "2" : "0");
        apply(m);
    }

    /* Smart Enhance mode: 0/1/2 menulis empat slider (preset overlay.cpp),
     * 3 Kustom hanya mode-nya. Slider disentuh manual -> panggil set
     * smart_mode=3 juga, seperti in-game. */
    public void applySmartMode(int mode) throws IOException {
        float[][] presets = {{100, 100, 100, 0}, {132, 119, 105, 2}, {92, 110, 112, -2}};
        String[] keys = {"smart_sat", "smart_sharp", "smart_contrast", "smart_bright"};
        Map<String, String> m = new LinkedHashMap<>();
        m.put("smart_mode", Integer.toString(mode));
        if (mode >= 0 && mode < 3)
            for (int i = 0; i < 4; i++) m.put(keys[i], formatFloat(presets[mode][i]));
        apply(m);
    }

    /* Reset satu keluarga key berpola untuk satu mode, mis.
     * resetOsb("emulator", "osb_pos_") = tombol Reset posisi in-game. */
    public void resetPrefixed(String prefix) throws IOException {
        Map<String, String> m = new LinkedHashMap<>();
        for (String k : snapshot().keySet())
            if (k.startsWith(prefix)) m.put(k, null);
        if (!m.isEmpty()) apply(m);
    }

    /* Reset semua seperti Help in-game: identitas (open_psid, online_id, np_*,
     * menu_hint_shown) dipertahankan; sisanya dihapus dari kedua file,
     * termasuk touch_intro_shown (intro sentuh tampil lagi, sama seperti
     * reset in-game). Pref launcher (preset/render/dll) TIDAK disentuh. */
    public void resetAll() throws IOException {
        Map<String, String> m = new LinkedHashMap<>();
        for (String k : snapshot().keySet())
            if (!RESET_KEEP.contains(k) && !k.startsWith("np_")) m.put(k, null);
        if (!m.isEmpty()) apply(m);
    }

    // ---------- cermin pref launcher (senran/*) <-> ini ----------
    /* Pref lama tetap ada selama koordinator belum melepas env NativActivity.
     * Aturan sinkron: setiap perubahan launcher WAJIB lewat export* di bawah
     * (menulis pref + ini sekaligus), dan onResume memanggil import* supaya
     * perubahan in-game tercermin ke pref. Tanpa export, ini basi dan import
     * akan menimpa pilihan launcher yang belum dimainkan. */
    private static SharedPreferences senran(Context c) {
        return c.getSharedPreferences("senran", Context.MODE_PRIVATE);
    }

    /* render pref: 1x|1_5x|2x_penuh|2x_pintar <-> render_scale+mode.
     * In-game bisa 3x..6x yang pref tidak bisa wakili: import mengembalikan
     * null dan pref dibiarkan; UI harus menampilkan nilai ini apa adanya. */
    public void exportRenderChoice(Context c, String render) throws IOException {
        Map<String, String> m = new LinkedHashMap<>();
        switch (render) {
            case "1_5x": m.put("render_scale", "1.5"); m.put("render_scale_mode", "0"); break;
            case "2x_penuh": m.put("render_scale", "2"); m.put("render_scale_mode", "0"); break;
            case "2x_pintar": m.put("render_scale", "2"); m.put("render_scale_mode", "1"); break;
            default: render = "1x"; m.put("render_scale", "1"); m.put("render_scale_mode", "0");
        }
        apply(m);
        senran(c).edit().putString("render", render).apply();
    }
    public String importRenderChoice(Context c) {
        if (!has("render_scale") && !has("render_scale_mode"))
            return senran(c).getString("render", "1x");
        double scale = getFloat("render_scale", 1);
        int mode = getInt("render_scale_mode", 0);
        String render = scale == 1 ? "1x" : scale == 1.5 ? "1_5x"
                : scale == 2 ? (mode == 1 ? "2x_pintar" : "2x_penuh") : null;
        if (render != null) senran(c).edit().putString("render", render).apply();
        return render;
    }

    /* shadow pref asli|lembut <-> shadow_filter 0|1. Nilai 2 (softer) hanya
     * ada di ini; import memetakannya ke lembut (pref lossy, ini tetap 2 --
     * tetapi env saat ini menimpanya, lihat Def.envShadow). */
    public void exportShadowChoice(Context c, String shadow) throws IOException {
        setInt("shadow_filter", "lembut".equals(shadow) ? 1 : 0);
        senran(c).edit().putString("shadow", "lembut".equals(shadow) ? "lembut" : "asli").apply();
    }
    public String importShadowChoice(Context c) {
        if (!has("shadow_filter")) return senran(c).getString("shadow", "asli");
        String shadow = getInt("shadow_filter", 1) == 0 ? "asli" : "lembut";
        senran(c).edit().putString("shadow", shadow).apply();
        return shadow;
    }

    /* aspect pref asli|fullscreen|21:9 <-> aspect_ratio native|window|21:9
     * (v76: 21:9 eksplisit, k konstan 1,322 sejak konstruktor kamera pertama;
     * rasio lain 16:10 dkk hanya di ini, import memetakannya ke asli). */
    public void exportAspectChoice(Context c, String aspect) throws IOException {
        String ratio = "fullscreen".equals(aspect) ? "window"
                : "21:9".equals(aspect) ? "21:9" : "native";
        set("aspect_ratio", ratio);
        senran(c).edit().putString("aspect",
                "fullscreen".equals(aspect) || "21:9".equals(aspect) ? aspect : "asli").apply();
    }
    public String importAspectChoice(Context c) {
        if (!has("aspect_ratio")) return senran(c).getString("aspect", "asli");
        String ratio = get("aspect_ratio");
        String aspect = "window".equals(ratio) ? "fullscreen"
                : "21:9".equals(ratio) ? "21:9" : "asli";
        senran(c).edit().putString("aspect", aspect).apply();
        return aspect;
    }

    /* hud pref bool <-> hud_display+osd. Import hanya bila in-game pernah
     * menyimpan hud_display/osd; kalau belum, pref adalah default awal. */
    public void exportHudChoice(Context c, boolean on) throws IOException {
        setHudDisplay(on);
        senran(c).edit().putBoolean("hud", on).apply();
    }
    public boolean importHudChoice(Context c) {
        boolean on;
        if (has("hud_display")) on = getBool("hud_display", false);
        else if (has("osd")) on = getInt("osd", 0) != 0;
        else return senran(c).getBoolean("hud", true);
        senran(c).edit().putBoolean("hud", on).apply();
        return on;
    }

    /* Preset (senran/preset) tidak punya key ini: ia bundel env di
     * NativActivity. Key yang ditimpa tiap preset, untuk badge UI
     * "ditimpa preset" dan supaya UI tidak menjanjikan efek yang env bunuh.
     * Seimbang menimpa apa pun hanya lewat pref render/shadow/aspect/hud. */
    public static Set<String> presetShadowedKeys(String preset) {
        /* v47: env render/shadow/aspect launch dilepas bila ini punya nilai,
         * dan RECOMP_ANISO/RECOMP_PRESENT_MODE launch.txt dihapus, jadi
         * Seimbang tidak menimpa apa pun. Hanya preset pemaksa yang menimpa.
         * v81 Lowest sengaja TIDAK menimpa apa pun saat Main: memilih/reset
         * Lowest menulis default rekomendasi sekali (applyLowest), sesudah
         * itu tiap item bebas diubah satu-satu dan tidak ditimpa launch.
         * Framegen sejak v73 mengikuti setting in-game di semua preset,
         * jadi tidak lagi ditandai ditimpa. */
        Set<String> s = new HashSet<>();
        if ("performa".equals(preset)) s.addAll(Arrays.asList("post_aa", "sharpen", "shadow_filter"));
        if ("maksimal".equals(preset) || "vita3k".equals(preset)) s.addAll(Arrays.asList(
                "render_scale", "render_scale_mode", "post_aa", "sharpen", "post_fast",
                "anisotropy", "shadow_filter", "effects_mode", "shadow_mode", "sub3d_scale"));
        return s;
    }

    /* v81 preset Lowest (perangkat lemah): tulis default rekomendasi
     * SEKALI saat dipilih atau saat reset-to-Lowest ditekan. Launch dengan
     * preset lowest tidak menulis ulang apa pun, jadi override satu-satu
     * sesudahnya persisten. HUD opacity/background dan frame_rate/Native 60
     * sengaja tidak disentuh (v82: Lowest tidak memaksa Native 60 mati/nyala;
     * di Helio G80 Native 60 tidak direkomendasikan). Render utama tetap 1x
     * (960x544); v116 menambah layer 3D 0,75x (sub3d_scale=1) di atasnya,
     * UI/HUD/tulisan tetap 1x. */
    /* v156 baseline performa: patch v146 dibalikin, sisain driver.
     * Texture budget tersimpan 256 (default v146) dinaikkan sekali ke 512
     * kecuali preset Lowest (HP RAM kecil tetap 256). Sesudah migrasi ini
     * pilihan satu-satu pemain tidak ditimpa lagi. */
    public void migrateTextureBudgetV156(Context c) {
        SharedPreferences pref = senran(c);
        if (pref.getBoolean("texture_budget_v156_migrated", false)) return;
        try {
            // v156: RAM guard -- G85 4GB log froze/white-screened in a session where
            // budget went 256->512->160; only migrate on >=6GB devices (T820 8GB).
            long totalMem = 0;
            try {
                ActivityManager am = c.getSystemService(ActivityManager.class);
                if (am != null) { ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo(); am.getMemoryInfo(mi); totalMem = mi.totalMem; }
            } catch (Exception ignored) { }
            if (totalMem >= 6L * 1024 * 1024 * 1024
                    && !"lowest".equals(pref.getString("preset", "seimbang"))
                    && getInt("texture_budget_mb", 512) == 256) {
                Map<String, String> m = new LinkedHashMap<>();
                m.put("texture_budget_mb", "512");
                apply(m);
            }
        } catch (IOException ignored) { }
        pref.edit().putBoolean("texture_budget_v156_migrated", true).apply();
    }

    public void applyLowest(Context c) throws IOException {
        Map<String, String> m = new LinkedHashMap<>();
        m.put("render_scale", "1");
        m.put("render_scale_mode", "0");
        m.put("effect_scale", "0.5");   // legacy, sejalan effects_mode=1
        m.put("effects_mode", "1");     // v112 Lowest: Efek Dikurangi (bukan Mati)
        m.put("shadow_mode", "2");      // v112 Lowest: Bayangan Mati
        m.put("sub3d_scale", "1");      // v116 Lowest: 3D 0,75x, UI/HUD/tulisan 1x (0,5x bisa dipilih satu-satu)
        m.put("lean_present", "1");
        m.put("framegen", "0");
        m.put("aspect", "fit");
        m.put("aspect_ratio", "native");
        m.put("post_aa", "0");          // v97: FXAA mati di Lowest (pass FXAA fullscreen di GPU lemah; bisa dinyalakan lagi satu-satu)
        m.put("sharpen", "0");
        m.put("smart_enhance", "0");
        m.put("anisotropy", "1");
        m.put("shadow_filter", "0");    // asli Vita 1 tap
        m.put("texture_budget_mb", "256");   // v97: cache 224 hampir penuh di log perangkat lemah (221 MB) + RAM aman -> 256
        m.put("thread_mode", "3");      // v112: Reset Lowest = Dinamis penuh, termasuk tepat 2 inti besar
        m.put("audio_backend", "1");    // v102: Cubeb
        m.put("audio_latency", "2");    // v103: Stabil 40/120 ms untuk perangkat lemah (T612 v102 masih crackle di 20/60)
        apply(m);
        senran(c).edit().putString("preset", "lowest")
                .putString("render", "1x")
                .putString("shadow", "asli")
                .putString("aspect", "asli").apply();
    }
}
