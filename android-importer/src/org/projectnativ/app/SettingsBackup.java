/* Save/restore setting APK Senran ke file JSON pilihan pengguna.
 *
 * Tujuan: membedakan efek APK/setting dari efek mod. File ini HANYA
 * berisi setting APK (settings.ini allowlist + pref launcher allowlist).
 * Mod tidak pernah dimasukkan: tidak ada file mod, nama/folder mod,
 * urutan/prioritas, status on/off, atau setting khusus mod Miyabi.
 * Restore juga tidak menyentuh mod yang sedang terpasang.
 *
 * Yang sengaja tidak ikut: data/save game, update/DLC terpasang, patch
 * bahasa teks game, driver GPU kustom, identitas/online, pilihan panel
 * Free Battle, dan flag migrasi/seen. Toggle Kostum DLC patch adalah
 * setting APK biasa dan ikut; file DLC-nya sendiri tidak ikut.
 */
package org.projectnativ.app;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;

public final class SettingsBackup {
    public static final String FORMAT = "senran-settings-backup";
    public static final int VERSION = 1;
    public static final int MAX_BYTES = 256 * 1024;

    private static final Set<String> EXCLUDED_SETTING_KEYS = new HashSet<>(Arrays.asList(
            // Setting khusus mod: jangan pernah masuk save setting.
            "miyabi_body_normal", "miyabi_body_transform", "yoruichi_body",
            // Identitas/online/jaringan bukan setting APK untuk A/B ini.
            "open_psid", "online_id", "private_server", "net_redirect",
            "menu_hint_shown"));

    /* Pref launcher yang benar-benar setting. language_id tidak ikut
     * karena itu status patch file game; driver ada di pref terpisah dan
     * file driver kustomnya tidak ikut, jadi pilihannya pun tidak. */
    private static final Map<String, Set<String>> LAUNCHER_STRING_VALUES =
            new LinkedHashMap<>();
    private static final Set<String> LAUNCHER_BOOL_KEYS = new HashSet<>(Arrays.asList(
            "hud", "freebattle_isolate"));
    static {
        LAUNCHER_STRING_VALUES.put("preset", setOf(
                "seimbang", "performa", "maksimal", "vita3k", "lowest"));
        LAUNCHER_STRING_VALUES.put("render", setOf(
                "1x", "1_5x", "2x_penuh", "2x_pintar", "2_5x", "3x", "4x", "5x", "6x"));
        LAUNCHER_STRING_VALUES.put("shadow", setOf("asli", "lembut"));
        LAUNCHER_STRING_VALUES.put("aspect", setOf("asli", "fullscreen", "21:9"));
        LAUNCHER_STRING_VALUES.put("ui_lang", setOf("id", "en"));
    }

    private static Set<String> setOf(String... values) {
        return Collections.unmodifiableSet(new HashSet<>(Arrays.asList(values)));
    }

    public static final class Backup {
        public final Map<String, String> settings;
        public final Map<String, Object> launcher;
        public final int ignoredKeys;

        Backup(Map<String, String> settings, Map<String, Object> launcher, int ignoredKeys) {
            this.settings = settings;
            this.launcher = launcher;
            this.ignoredKeys = ignoredKeys;
        }
    }

    public static final class RestorePlan {
        /* Nilai null = hapus key (kembali default), supaya restore persis
         * keadaan saat save, bukan gabungan dengan setting sekarang. */
        public final Map<String, String> settingChanges;
        public final Map<String, Object> launcherValues;
        public final int ignoredKeys;

        RestorePlan(Map<String, String> settingChanges,
                    Map<String, Object> launcherValues, int ignoredKeys) {
            this.settingChanges = settingChanges;
            this.launcherValues = launcherValues;
            this.ignoredKeys = ignoredKeys;
        }
    }

    private SettingsBackup() { }

    public static boolean isBackupSettingKey(String key) {
        if (key == null || EXCLUDED_SETTING_KEYS.contains(key)
                || key.startsWith("np_") || key.startsWith("mod_")
                || key.startsWith("mods_")) return false;
        if (SettingsStore.def(key) != null) return true;
        if (Arrays.asList(SettingsStore.PAD_BINDS).contains(key)) return true;
        for (String mode : SettingsStore.OSB_MODES) {
            /* Runtime juga punya ctrl "camera" (di luar OSB_CTRLS launcher)
             * dan key on/off per tombol vc200. */
            String[] ctrls = Arrays.copyOf(SettingsStore.OSB_CTRLS,
                    SettingsStore.OSB_CTRLS.length + 1);
            ctrls[ctrls.length - 1] = "camera";
            for (String ctrl : ctrls) {
                if (key.equals("osb_pos_" + mode + "_" + ctrl)
                        || key.equals("osb_scale_" + mode + "_" + ctrl)
                        || key.equals("osb_alpha_" + mode + "_" + ctrl)
                        || key.equals("osb_label_" + mode + "_" + ctrl)
                        || key.equals("osb_on_" + mode + "_" + ctrl)) return true;
            }
            for (int i = 0; i < 8; i++)
                if (key.equals("osb_macro_" + mode + "_custom" + i)) return true;
        }
        return false;
    }

    public static boolean isLauncherKey(String key) {
        return LAUNCHER_STRING_VALUES.containsKey(key) || LAUNCHER_BOOL_KEYS.contains(key);
    }

    /* Snapshot efektif yang ada di file saja. Key absen tetap absen di
     * backup; restore menghapusnya lagi (default), bukan menulis default
     * eksplisit yang bisa mengubah perilaku legacy seperti mob_low. */
    public static Backup capture(SettingsStore store, Map<String, Object> launcherPrefs) {
        TreeMap<String, String> settings = new TreeMap<>();
        for (Map.Entry<String, String> e : store.snapshot().entrySet()) {
            if (!isBackupSettingKey(e.getKey())) continue;
            settings.put(e.getKey(), SettingsStore.validate(e.getKey(), e.getValue()));
        }
        TreeMap<String, Object> launcher = new TreeMap<>();
        if (launcherPrefs != null) {
            for (Map.Entry<String, Object> e : launcherPrefs.entrySet()) {
                if (!isLauncherKey(e.getKey())) continue;
                launcher.put(e.getKey(), validateLauncher(e.getKey(), e.getValue()));
            }
        }
        return new Backup(settings, launcher, 0);
    }

    public static String encode(Backup backup, long createdAtMillis) {
        StringBuilder out = new StringBuilder();
        out.append("{\n");
        out.append("  \"format\": ").append(jsonString(FORMAT)).append(",\n");
        out.append("  \"version\": ").append(VERSION).append(",\n");
        out.append("  \"created_at_ms\": ").append(createdAtMillis).append(",\n");
        out.append("  \"mods_included\": false,\n");
        out.append("  \"settings\": {");
        appendStringMap(out, backup.settings, "    ");
        out.append("\n  },\n");
        out.append("  \"launcher\": {");
        boolean first = true;
        for (Map.Entry<String, Object> e : new TreeMap<>(backup.launcher).entrySet()) {
            out.append(first ? "\n" : ",\n");
            first = false;
            out.append("    ").append(jsonString(e.getKey())).append(": ");
            Object v = e.getValue();
            out.append(v instanceof Boolean ? v.toString() : jsonString(String.valueOf(v)));
        }
        out.append(first ? "}\n" : "\n  }\n");
        out.append("}\n");
        return out.toString();
    }

    private static void appendStringMap(StringBuilder out, Map<String, String> map,
                                        String indent) {
        boolean first = true;
        for (Map.Entry<String, String> e : new TreeMap<>(map).entrySet()) {
            out.append(first ? "\n" : ",\n");
            first = false;
            out.append(indent).append(jsonString(e.getKey())).append(": ")
                    .append(jsonString(e.getValue()));
        }
    }

    public static Backup decode(String text) {
        if (text == null || text.length() > MAX_BYTES)
            throw new IllegalArgumentException("file setting kosong/terlalu besar");
        Object parsed = new JsonParser(text).parseDocument();
        if (!(parsed instanceof Map))
            throw new IllegalArgumentException("file setting bukan objek JSON");
        @SuppressWarnings("unchecked")
        Map<String, Object> root = (Map<String, Object>) parsed;
        if (!FORMAT.equals(root.get("format")))
            throw new IllegalArgumentException("bukan file save setting Senran");
        Object version = root.get("version");
        if (!(version instanceof Number) || ((Number) version).intValue() != VERSION
                || ((Number) version).doubleValue() != VERSION)
            throw new IllegalArgumentException("versi file setting tidak didukung");
        if (Boolean.TRUE.equals(root.get("mods_included")))
            throw new IllegalArgumentException("file setting mengaku berisi mod");

        int ignored = 0;
        TreeMap<String, String> settings = new TreeMap<>();
        Object rawSettings = root.get("settings");
        if (!(rawSettings instanceof Map))
            throw new IllegalArgumentException("bagian settings tidak ada");
        @SuppressWarnings("unchecked")
        Map<String, Object> settingMap = (Map<String, Object>) rawSettings;
        if (settingMap.size() > 512)
            throw new IllegalArgumentException("terlalu banyak setting");
        for (Map.Entry<String, Object> e : settingMap.entrySet()) {
            if (!isBackupSettingKey(e.getKey())) { ignored++; continue; }
            if (!(e.getValue() instanceof String))
                throw new IllegalArgumentException("nilai setting " + e.getKey() + " bukan teks");
            settings.put(e.getKey(),
                    SettingsStore.validate(e.getKey(), (String) e.getValue()));
        }

        TreeMap<String, Object> launcher = new TreeMap<>();
        Object rawLauncher = root.get("launcher");
        if (rawLauncher != null) {
            if (!(rawLauncher instanceof Map))
                throw new IllegalArgumentException("bagian launcher tidak sah");
            @SuppressWarnings("unchecked")
            Map<String, Object> launcherMap = (Map<String, Object>) rawLauncher;
            if (launcherMap.size() > 32)
                throw new IllegalArgumentException("terlalu banyak setting launcher");
            for (Map.Entry<String, Object> e : launcherMap.entrySet()) {
                if (!isLauncherKey(e.getKey())) { ignored++; continue; }
                launcher.put(e.getKey(), validateLauncher(e.getKey(), e.getValue()));
            }
        }
        return new Backup(settings, launcher, ignored);
    }

    /* Rencana restore persis: semua key allowlist yang sekarang ada tetapi
     * tidak ada di backup dihapus. Key mod/identitas/tak dikenal yang ada
     * sekarang tidak disentuh sama sekali. */
    public static RestorePlan restorePlan(SettingsStore store, Backup backup) {
        LinkedHashMap<String, String> changes = new LinkedHashMap<>();
        for (String key : store.snapshot().keySet()) {
            if (isBackupSettingKey(key) && !backup.settings.containsKey(key))
                changes.put(key, null);
        }
        for (Map.Entry<String, String> e : backup.settings.entrySet())
            changes.put(e.getKey(), SettingsStore.validate(e.getKey(), e.getValue()));
        return new RestorePlan(changes, new TreeMap<>(backup.launcher), backup.ignoredKeys);
    }

    private static Object validateLauncher(String key, Object value) {
        if (LAUNCHER_BOOL_KEYS.contains(key)) {
            if (!(value instanceof Boolean))
                throw new IllegalArgumentException("setting launcher " + key + " harus true/false");
            return value;
        }
        Set<String> allowed = LAUNCHER_STRING_VALUES.get(key);
        if (allowed == null || !(value instanceof String) || !allowed.contains(value))
            throw new IllegalArgumentException("setting launcher " + key + " tidak sah");
        return value;
    }

    private static String jsonString(String s) {
        StringBuilder out = new StringBuilder("\"");
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            switch (c) {
                case '"': out.append("\\\""); break;
                case '\\': out.append("\\\\"); break;
                case '\b': out.append("\\b"); break;
                case '\f': out.append("\\f"); break;
                case '\n': out.append("\\n"); break;
                case '\r': out.append("\\r"); break;
                case '\t': out.append("\\t"); break;
                default:
                    if (c < 0x20) out.append(String.format("\\u%04x", (int) c));
                    else out.append(c);
            }
        }
        return out.append('"').toString();
    }

    /* Parser JSON kecil untuk format ini saja: objek/teks/angka/bool/null.
     * Array ditolak; duplikat key ditolak supaya file ambigu tidak lolos. */
    private static final class JsonParser {
        private final String text;
        private int pos;

        JsonParser(String text) { this.text = text; }

        Object parseDocument() {
            Object value = parseValue();
            skipSpace();
            if (pos != text.length()) fail("isi tambahan sesudah JSON");
            return value;
        }

        private Object parseValue() {
            skipSpace();
            if (pos >= text.length()) fail("JSON terpotong");
            char c = text.charAt(pos);
            if (c == '{') return parseObject();
            if (c == '"') return parseString();
            if (c == 't') return parseLiteral("true", Boolean.TRUE);
            if (c == 'f') return parseLiteral("false", Boolean.FALSE);
            if (c == 'n') return parseLiteral("null", null);
            if (c == '-' || (c >= '0' && c <= '9')) return parseNumber();
            fail("nilai JSON tidak didukung");
            return null;
        }

        private Map<String, Object> parseObject() {
            expect('{');
            LinkedHashMap<String, Object> out = new LinkedHashMap<>();
            skipSpace();
            if (consume('}')) return out;
            while (true) {
                skipSpace();
                if (pos >= text.length() || text.charAt(pos) != '"')
                    fail("key JSON harus teks");
                String key = parseString();
                skipSpace();
                expect(':');
                Object value = parseValue();
                if (out.containsKey(key)) fail("key JSON duplikat: " + key);
                out.put(key, value);
                skipSpace();
                if (consume('}')) return out;
                expect(',');
            }
        }

        private String parseString() {
            expect('"');
            StringBuilder out = new StringBuilder();
            while (pos < text.length()) {
                char c = text.charAt(pos++);
                if (c == '"') return out.toString();
                if (c < 0x20) fail("karakter kontrol di teks JSON");
                if (c != '\\') { out.append(c); continue; }
                if (pos >= text.length()) fail("escape JSON terpotong");
                char e = text.charAt(pos++);
                switch (e) {
                    case '"': out.append('"'); break;
                    case '\\': out.append('\\'); break;
                    case '/': out.append('/'); break;
                    case 'b': out.append('\b'); break;
                    case 'f': out.append('\f'); break;
                    case 'n': out.append('\n'); break;
                    case 'r': out.append('\r'); break;
                    case 't': out.append('\t'); break;
                    case 'u':
                        if (pos + 4 > text.length()) fail("escape unicode terpotong");
                        try {
                            out.append((char) Integer.parseInt(text.substring(pos, pos + 4), 16));
                        } catch (NumberFormatException ex) {
                            fail("escape unicode tidak sah");
                        }
                        pos += 4;
                        break;
                    default: fail("escape JSON tidak sah");
                }
            }
            fail("teks JSON tidak ditutup");
            return "";
        }

        private Number parseNumber() {
            int start = pos;
            if (pos < text.length() && text.charAt(pos) == '-') pos++;
            while (pos < text.length() && "0123456789.eE+-".indexOf(text.charAt(pos)) >= 0)
                pos++;
            try {
                return Double.parseDouble(text.substring(start, pos));
            } catch (NumberFormatException e) {
                fail("angka JSON tidak sah");
                return 0;
            }
        }

        private Object parseLiteral(String literal, Object value) {
            if (!text.startsWith(literal, pos)) fail("literal JSON tidak sah");
            pos += literal.length();
            return value;
        }

        private void skipSpace() {
            while (pos < text.length()) {
                char c = text.charAt(pos);
                if (c != ' ' && c != '\n' && c != '\r' && c != '\t') return;
                pos++;
            }
        }

        private boolean consume(char c) {
            if (pos < text.length() && text.charAt(pos) == c) { pos++; return true; }
            return false;
        }

        private void expect(char c) {
            if (!consume(c)) fail("JSON mengharapkan '" + c + "'");
        }

        private void fail(String message) {
            throw new IllegalArgumentException(message + " (posisi " + pos + ")");
        }
    }

    /* Untuk laporan UI/simulasi tanpa membocorkan nilai setting. */
    public static List<String> settingKeys(Backup backup) {
        return new ArrayList<>(backup.settings.keySet());
    }
}
