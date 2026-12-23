/* Senran v47: lapisan baca/tulis bersama untuk setting in-game (tab Display/Game/
 * Controls/Performance di overlay.cpp (Help dihapus v194, menu_lang ke Game)) dari tampilan awal launcher, sinkron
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
            "cheat_hp", "cheat_sp", "cheat_zeni", "miyabi_body_normal", "miyabi_body_transform", "yoruichi_body"));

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
            "Resolusi manual 1x/1,5x/2x/2,5x/3x/4x/5x/6x; nilai lama 0,5x/0,75x dimigrasi ke 1x; Maksimal/Vita3K-like tetap memaksa 2x"),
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
        bool("mapped_cache", "Performance", true, Timing.LIVE,
            "Cache mapped default nyala di semua HP; pilihan tersimpan tetap dihormati"),
        bool("dlc_patch_costume", "Game", false, Timing.RESTART,
            "v189 DLC tahap A eksperimen default mati=v188; nyala registrasi kostum/aksesori/rambut patch saja, berlaku Main berikutnya"),
        bool("present_pacing", "Display", true, Timing.LIVE,
            "v84: anti-flicker mailbox, tidak submit dua present dalam satu refresh; frame terbaru tetap menang. Default nyala, matikan untuk A/B perilaku v83"),
        integer("frame_rate", "Performance", 30, 30, 120, Timing.LIVE,
            "FPS utama: 30 asli (default), Native 45/60, atau Native 90/120 eksperimental (jauh lebih berat; aplikasi meminta mode layar 90/120 Hz, panel Hz lebih rendah membatasi frame unik yang tampil; target <=60 vote refresh dibersihkan/hemat); movie tetap 30. Nilai lain di-snap ke bawah ke 30/45/60/90/120 saat ditulis (validate). Framegen tidak aktif di base 90/120"),
        choice("framegen", "Performance", "0", Timing.LIVE,
            "pengali framegen x100: 150=1,5x (30->45), 200=2x (30->60, Native45->90, Native60->120 disubmit; output 90/120 eksperimental, aplikasi meminta mode layar setinggi itu dan panel Hz lebih rendah membatasi frame unik). Nilai lama 1 = 200 hanya di base 30. Kombinasi tidak valid tetap tersimpan tapi tidak aktif. Mengikuti setting in-game di semua preset termasuk 2x; default mati",
            "0", "150", "200"),
        choice("aspect", "Display", "fit", Timing.LIVE,
            "v189: baris launcher dihapus (dobel dengan Hor+); nilai dipaksa fit/Pas oleh migrateAspectFit + exportAspectChoice, pilihan layar tunggal aspect_ratio",
            "fit", "stretch", "fill"),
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
        integer("texture_budget_mb", "Performance", 256, 160, 512, Timing.RESTART,
            "default 256 MB di semua perangkat (keputusan Nelliel 2026-12-22); nilai tersimpan pengguna (termasuk 512) tetap dihormati dan tidak dimigrasi paksa, pilihan 160-512 tetap tersedia, Lowest menulis 256. Diterjemahkan NativActivity ke RECOMP_GPU_TEX_BUDGET_MB tiap Main; berlaku Main berikutnya"),
        integer("thread_mode", "Performance", 0, 0, 3, Timing.RESTART,
            "v112: 0 Normal (default), 1 mode 2 inti besar, 2 Normal+audio stabil, 3 Dinamis penuh termasuk tepat 2 inti besar (monitor thread movable tersibuk, evict thread ringan ke inti kecil, audio CRI/Cubeb nice -16 best-effort, aq/render/window dilindungi); berlaku Main berikutnya"),
        // ---- Game ----
        choice("game_lang", "Game", "auto", Timing.RESTART,
            "bahasa sistem Vita yang dilihat game; BEDA dari patch Bahasa Indonesia launcher (senran/language_id) dan menu_lang",
            "auto", "en_us", "en_gb", "de", "fr", "es", "it", "nl", "pt", "pt_br",
            "pl", "fi", "sv", "da", "no", "tr", "ru", "ja", "ko", "zh_hans", "zh_hant"),
        /* v194 keputusan Nelliel: tab Bantuan/Help dihapus, bahasa menu
         * ke Game (juga tetap di panel BAHASA launcher). Key/nilai
         * auto/en/id/de tidak berubah; tab in-game native di overlay.cpp
         * di luar file ini. */
        choice("menu_lang", "Game", "auto", Timing.LIVE,
            "bahasa menu overlay saja (auto/en/id/de); key sama dengan pilihan Bahasa di menu dalam game, "
            + "terpisah dari patch Bahasa Indonesia game (senran/language_id); dari launcher berlaku Main berikutnya",
            "auto", "en", "id", "de"),
        flt("volume", "Game", "1", 0, 1, Timing.LIVE, null),
        integer("audio_backend", "Game", 0, 0, 1, Timing.RESTART,
            "default SDL low latency (2026-12-22, fresh saja; nilai tersimpan dihormati): 0 SDL (default, fallback v6), 1 Cubeb callback ring tanpa silence top-up/banking; berlaku Main berikutnya"),
        integer("audio_latency", "Game", 0, 0, 2, Timing.RESTART,
            "default Rendah/Cepat (fresh saja; nilai tersimpan dihormati): 0 Rendah 20/60 ms (default), 1 Seimbang 40/90, 2 Stabil 40/120 (Reset ke Lowest menulis 2); profil ini dipakai jalur Cubeb, SDL memakai buffer kecil 256 frame; berlaku Main berikutnya"),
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
        bool("yoruichi_body", "Game", true, Timing.LIVE,
            "vc233 badan dress Ryofu Ninja30: 1 Yoruichi (default), 0 Ryofu asli; kepala/senjata/efek/UI tetap Yoruichi; mandiri dari Miyabi; berlaku load kostum/misi berikutnya"),
        // ---- Controls (Android: touch-first, tanpa keyboard/mouse) ----
        choice("osb", "Controls", "auto", Timing.MENU_CLOSE, null, "auto", "on", "off"),
        flt("osb_size", "Controls", "1", 0.75, 1.5, Timing.MENU_CLOSE, null),
        flt("osb_alpha", "Controls", "0.5", 0.05, 1, Timing.MENU_CLOSE, null),
        choice("osb_layout_preset", "Controls", "standard", Timing.MENU_CLOSE,
            "hanya untuk mode Emulator; Macro/Mobile memakai layout-nya sendiri",
            "standard", "compact", "wide"),
        choice("osb_touch_mode", "Controls", "mobile", Timing.MENU_CLOSE, null,
            "emulator", "macro", "mobile"),
        bool("osb_labels", "Controls", true, Timing.MENU_CLOSE,
            "tulisan di tombol layar (Attack/Dash/Select/...); mati = ikon saja, label kustom tersimpan; editor layout tetap menampilkan tulisan"),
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
            "vc217 shader prep: pertama kali main semua program shader dari file game dikompilasi dulu sebelum main (kartu progres + Lewati, marker all_shaders_vc217.done sekali saja), start berikutnya di belakang; antrean dibatasi di perangkat 4 GB; berlaku Main berikutnya/restart"),
        bool("freq_test", "Performance", false, Timing.RESTART,
            "Mode performa default mati; menyalakan perlu peringatan panas/baterai; berlaku setelah restart"),
        bool("adpf", "Performance", true, Timing.RESTART,
            "ADPF (Performance Hint) auto ON di Android 12+ (vc217), toggle tetap bisa OFF dan pilihan tersimpan menang; memberi tahu Android saat frame terlambat supaya clock bisa naik; Android 11 tidak berlaku; berlaku Main berikutnya"),
        integer("mob_res_pct", "Display", 100, 10, 100, Timing.LIVE,
            "vc217 Resolusi mob slider 10-100% langkah 5, default 100=penuh/asli: mob biasa zako EN00 + garis tepinya dirender sebesar persen itu dari resolusi scene (geometri badan EN00 yang menentukan, program outline Senran sama dengan karakter utama), karakter utama/bos/playable tetap penuh; 10% sangat buram; Lowest menulis 50 sekali; Maksimal/Vita3K-like memaksa 100 lewat env tanpa menimpa pilihan tersimpan; berlaku langsung in-game"),
        bool("mob_low", "Display", false, Timing.LIVE,
            "legacy vc217: baris disembunyikan; selama mob_res_pct belum pernah tersimpan, 1 -> Resolusi mob 50%, 0/tidak ada -> 100%. Slider Resolusi mob menjaga key ini sinkron (persen <100) supaya turun versi tetap render mob 0,5x"),
        integer("mob_low_pct", "Display", 100, 0, 100, Timing.LIVE,
            "legacy: nilai lama tersimpan tetap, tidak dipakai dan barisnya disembunyikan sejak vc217 Render mob 0,5x"),
        bool("diag_hitch", "Performance", false, Timing.RESTART,
            "Log frame lambat default mati; berlaku setelah restart")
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
    /* vc217 Resolusi mob efektif: mob_res_pct tersimpan menang
     * (di-clamp 10..100, dibulatkan ke langkah slider 5%); belum
     * pernah tersimpan -> legacy mob_low (1 -> 50%, 0/absen -> 100%),
     * sama persis dengan gfx_gpu.c mob_res_pct(). */
    public int mobResPct() {
        if (has("mob_res_pct")) {
            int pct = getInt("mob_res_pct", 100);
            pct = Math.max(10, Math.min(100, pct));
            return Math.max(10, Math.min(100, (int) Math.round(pct / 5.0) * 5));
        }
        return getBool("mob_low", false) ? 50 : 100;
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
                int iv = (int) clamp(v, d.min, d.max);
                if ("frame_rate".equals(key))   /* hanya 30/45/60/90/120: snap ke bawah */
                    iv = iv >= 120 ? 120 : iv >= 90 ? 90 : iv >= 60 ? 60 : iv >= 45 ? 45 : 30;
                if ("mob_res_pct".equals(key))   /* slider langkah 5% */
                    iv = (int) clamp(Math.round(iv / 5.0) * 5, d.min, d.max);
                return Integer.toString(iv);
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
        /* frame_rate dan framegen TIDAK saling eksklusif (30->45/60,
         * 45->90, 60->120). Kombinasi tidak valid (45+150, 60+150, legacy
         * 1 di 45/60, framegen di base 90/120) tetap tersimpan apa adanya;
         * runtime membuatnya tidak aktif dan UI melabelinya -- tidak
         * pernah ditulis ulang diam-diam. */
        Map<String, String> normalized = new LinkedHashMap<>(changes);
        /* vc217: slider Resolusi mob menjaga legacy mob_low sinkron
         * (persen <100 -> 1) untuk turun versi; hapus key (null, mis.
         * resetAll) tidak menghidupkan lagi mob_low. */
        String mobRes = normalized.get("mob_res_pct");
        if (mobRes != null && !normalized.containsKey("mob_low")) {
            int pct = Integer.parseInt(validate("mob_res_pct", mobRes));
            normalized.put("mob_low", pct < 100 ? "1" : "0");
        }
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

    /* Render pref <-> render_scale+mode. Resolusi utama minimum 1x;
     * pilihan manual sampai 6x. Nilai lama 0,5x/0,75x dimigrasi ke 1x.
     * Render 3D (sub3d_scale) terpisah dan tetap punya 0,75x/0,5x. */
    public void exportRenderChoice(Context c, String render) throws IOException {
        Map<String, String> m = new LinkedHashMap<>();
        switch (render) {
            case "1_5x": m.put("render_scale", "1.5"); m.put("render_scale_mode", "0"); break;
            case "2x_penuh": m.put("render_scale", "2"); m.put("render_scale_mode", "0"); break;
            case "2x_pintar": m.put("render_scale", "2"); m.put("render_scale_mode", "1"); break;
            case "2_5x": m.put("render_scale", "2.5"); m.put("render_scale_mode", "0"); break;
            case "3x": m.put("render_scale", "3"); m.put("render_scale_mode", "0"); break;
            case "4x": m.put("render_scale", "4"); m.put("render_scale_mode", "0"); break;
            case "5x": m.put("render_scale", "5"); m.put("render_scale_mode", "0"); break;
            case "6x": m.put("render_scale", "6"); m.put("render_scale_mode", "0"); break;
            default: render = "1x"; m.put("render_scale", "1"); m.put("render_scale_mode", "0");
        }
        apply(m);
        senran(c).edit().putString("render", render).apply();
    }
    public String importRenderChoice(Context c) {
        String pref = senran(c).getString("render", "1x");
        if (!has("render_scale") && !has("render_scale_mode")) {
            /* Pilihan sah hanya 1/1,5/2/2,5/3/4/5/6x (2x dua cara);
             * nilai lama 0,5x/0,75x dan nilai tak dikenal -> 1x. */
            switch (pref) {
                case "1x": case "1_5x": case "2x_penuh": case "2x_pintar":
                case "2_5x": case "3x": case "4x": case "5x": case "6x":
                    return pref;
                default:
                    try { exportRenderChoice(c, "1x"); } catch (IOException ignored) { }
                    return "1x";
            }
        }
        double scale = getFloat("render_scale", 1);
        int mode = getInt("render_scale_mode", 0);
        if (scale < 1) {   /* migrasi aman: resolusi utama lama di bawah 1x -> 1x */
            try { exportRenderChoice(c, "1x"); } catch (IOException ignored) { }
            return "1x";
        }
        String render = scale == 1 ? "1x" : scale == 1.5 ? "1_5x"
                : scale == 2 ? (mode == 1 ? "2x_pintar" : "2x_penuh")
                : scale == 2.5 ? "2_5x" : scale == 3 ? "3x" : scale == 4 ? "4x"
                : scale == 5 ? "5x" : scale == 6 ? "6x" : null;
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
     * rasio lain 16:10 dkk hanya di ini, import memetakannya ke asli).
     * v189 satu pilihan layar Hor+ saja: aspect (Pas/Regang/Isi) tidak
     * lagi pilihan pengguna dan selalu dipaksa fit/Pas -- gambar tidak
     * pernah diregang/dipotong, pelebaran hanya lewat Hor+. */
    public void migrateAspectFit() {
        try {
            if (!"fit".equals(get("aspect"))) set("aspect", "fit");
        } catch (IOException ignored) { /* dicoba lagi export/import berikutnya */ }
    }
    public void exportAspectChoice(Context c, String aspect) throws IOException {
        String ratio = "fullscreen".equals(aspect) ? "window"
                : "21:9".equals(aspect) ? "21:9" : "native";
        Map<String, String> m = new LinkedHashMap<>();
        m.put("aspect_ratio", ratio);
        m.put("aspect", "fit");   /* v189 Pas paksa, atomik dengan Hor+ */
        apply(m);
        senran(c).edit().putString("aspect",
                "fullscreen".equals(aspect) || "21:9".equals(aspect) ? aspect : "asli").apply();
    }
    public String importAspectChoice(Context c) {
        migrateAspectFit();   /* v189: perubahan in-game pun kembali Pas */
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
                "anisotropy", "shadow_filter", "effects_mode", "shadow_mode", "sub3d_scale",
                "mob_res_pct", "mob_low"));   /* vc217: Maksimal/Vita3K-like mob penuh 100% via env */
        return s;
    }

    /* v81 preset Lowest (perangkat lemah): tulis default rekomendasi
     * SEKALI saat dipilih atau saat reset-to-Lowest ditekan. Launch dengan
     * preset lowest tidak menulis ulang apa pun, jadi override satu-satu
     * sesudahnya persisten. HUD opacity/background dan frame_rate
     * (Native 45/60/90/120) sengaja tidak disentuh (v82: Lowest tidak
     * memaksa Native mati/nyala;
     * di Helio G80 Native 60 tidak direkomendasikan). Render utama tetap 1x
     * (960x544); v116 menambah layer 3D 0,75x (sub3d_scale=1) di atasnya,
     * UI/HUD/tulisan tetap 1x. */
    /* Migrasi v156 DIPENSIUNKAN (2026-12-22): dulu texture budget
     * tersimpan 256 dinaikkan sekali ke 512 di perangkat RAM >=6GB
     * non-Lowest. Default sekarang 256 MB di semua perangkat dan pilihan
     * tersimpan pengguna selalu dihormati -- tersimpan 512 tidak
     * diturunkan paksa, tersimpan 256 tidak dinaikkan paksa. Method ini
     * hanya menandai flag lama supaya migrasi v156 tidak pernah jalan
     * lagi (termasuk bila pengguna turun versi lalu naik lagi); nilai
     * texture_budget_mb tidak disentuh sama sekali. */
    public void migrateTextureBudgetV156(Context c) {
        SharedPreferences pref = senran(c);
        if (!pref.getBoolean("texture_budget_v156_migrated", false))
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
        m.put("texture_budget_mb", "256");   // sama dengan default semua perangkat; Lowest menulisnya eksplisit sekali saat dipilih
        m.put("thread_mode", "3");      // v112: Reset Lowest = Dinamis penuh, termasuk tepat 2 inti besar
        m.put("audio_backend", "1");    // v102: Cubeb
        m.put("mob_res_pct", "50");         // vc217 Lowest: Resolusi mob 50% (slider bisa diubah satu-satu, 100=penuh)
        m.put("mob_low", "1");            // legacy sinkron untuk turun versi
        m.put("mapped_cache", "1");       // default baru: nyala semua HP
        m.put("freq_test", "0");          // Mode performa default mati (panas/baterai)
        m.put("diag_hitch", "0");         // Log frame lambat default mati
        m.put("perf_log", "0");
        m.put("audio_latency", "2");    // v103: Stabil 40/120 ms untuk perangkat lemah (T612 v102 masih crackle di 20/60)
        apply(m);
        senran(c).edit().putString("preset", "lowest")
                .putString("render", "1x")
                .putString("shadow", "asli")
                .putString("aspect", "asli").apply();
    }
}
