package org.projectnativ.app;

import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.provider.DocumentsContract;
import android.util.Base64;

import org.json.JSONObject;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.UUID;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/* v97: "Upload logs ke Drive".
 *
 * Folder Drive komz/logs dibagikan public reader-only (siapa pun dengan
 * link bisa melihat/mengunduh, TIDAK bisa upload/hapus). Karena itu HP
 * sembarang tidak bisa menulis ke folder itu langsung:
 *  - Jalur utama (setelah setup sekali oleh pemilik): endpoint upload
 *    milik pemilik (mis. Google Apps Script web app yang berjalan sebagai
 *    pemilik Drive). App POST bundle zip (base64 JSON) + metadata;
 *    endpoint yang membuat logs/<chipset>/<versi>/, menulis bundle, dan
 *    menghapus bundle lama device-hash yang sama. Tidak ada kredensial
 *    Google di APK. Endpoint pemilik sudah ter-deploy (v98) dan URL-nya
 *    ada di LOG_UPLOAD_ENDPOINT_URL di bawah.
 *  - Fallback pemilik: SAF ACTION_OPEN_DOCUMENT_TREE ke folder logs
 *    (hanya akun pemilik/writer yang bisa), izin URI persisten, subfolder
 *    chipset/versi dibuat via DocumentsContract, bundle lama se-HP
 *    dihapus sesudah upload baru sukses.
 *
 * Bundle: metadata.json + session.log + session.prev.log + fulllog.log
 * + fulllog.prev.log (semua disanitasi seperti DiagnosticsExport) +
 * perf CSV terbaru (maks 2) dari perflog/. fulllog ditulis native di
 * folder data game yang sama; ekor fulllog terbaru diprioritaskan dan
 * dipotong bertahap (penanda di dalam file + metadata.json) supaya
 * bundle tidak ditolak endpoint gara-gara fulllog (zip <= 5 MiB,
 * isi <= 24 MiB). Tanpa data game/PKG/work.bin/save/kredensial.
 * Device hash = ID acak app-private (bukan IMEI/serial/Android ID),
 * di-hash SHA-256 10 hex. */
final class LogUpload {
    /* Endpoint pemilik ter-deploy (Apps Script "Senran Log Upload",
     * Execute as owner, Anyone). URL ini bukan kredensial. */
    static final String LOG_UPLOAD_ENDPOINT_URL =
            "[REDACTED-LOG-ENDPOINT]";
    static final String LOGS_FOLDER_URL =
            "[REDACTED-DRIVE-FOLDER]";

    private static final String PREFS = "log_upload";
    private static final Pattern IDENTITY =
            Pattern.compile("^([ \\t]*(?:open_psid|online_id|np_[a-z_]*)[ \\t]*=[ \\t]*).*$");
    private static final int MAX_PERF = 2;
    private static final long MAX_BUNDLE_BYTES = 5L << 20;   // batas endpoint pemilik (zip)
    private static final long MAX_UNZIPPED_BYTES = 24L << 20; // batas endpoint pemilik (isi)
    /* Target isi awal di bawah batas endpoint: sisa ruang untuk
     * metadata/penanda dan pengembangan sanitasi baris tidak valid. */
    private static final long UNZIPPED_BUDGET_BYTES = 23L << 20;
    /* Ekor log yang diambil pada percobaan pertama. fulllog terbaru
     * paling besar: itu log penuh untuk membaca apa yang salah.
     * Bila zip hasil ternyata > 5 MiB, BundlePlan.shrink memotong
     * bertahap dari yang paling tidak penting (fulllog.prev dulu,
     * fulllog terbaru terakhir) lalu bundle ditulis ulang. */
    static final long SESSION_TAIL_BYTES = 3_000_000L;
    static final long FULLLOG_TAIL_BYTES = 12_000_000L;
    static final long FULLLOG_PREV_TAIL_BYTES = 3_000_000L;

    static final class Result {
        final String path;      // logs/<chipset>/<versi>/<file>
        final int deleted;      // bundle lama se-HP yang terhapus
        final boolean endpoint; // true = endpoint pemilik, false = SAF
        Result(String path, int deleted, boolean endpoint) {
            this.path = path; this.deleted = deleted; this.endpoint = endpoint;
        }
    }

    static boolean endpointConfigured() { return LOG_UPLOAD_ENDPOINT_URL.startsWith("https://"); }

    /* ---------- identitas HP (acak, app-private) ---------- */
    static String deviceHash(Context c) {
        SharedPreferences p = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        String id = p.getString("device_id", null);
        if (id == null || id.isEmpty()) {
            id = UUID.randomUUID().toString();
            p.edit().putString("device_id", id).apply();
        }
        return hash10(id);
    }

    /* Rahasia per-install (bukan identitas HP): membuktikan bundle lama
     * memang milik install ini sebelum endpoint menghapusnya. Disimpan
     * privat di app, dikirim hanya lewat HTTPS ke endpoint pemilik;
     * server menyimpan hash-nya saja. Bukan kredensial Google. */
    static String deviceSecret(Context c) {
        SharedPreferences p = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        String secret = p.getString("device_secret", null);
        if (secret == null || secret.isEmpty()) {
            byte[] raw = new byte[32];
            new java.security.SecureRandom().nextBytes(raw);
            secret = Base64.encodeToString(raw, Base64.URL_SAFE | Base64.NO_WRAP | Base64.NO_PADDING);
            p.edit().putString("device_secret", secret).apply();
        }
        return secret;
    }

    static String hash10(String s) {
        try {
            byte[] d = MessageDigest.getInstance("SHA-256").digest(s.getBytes(StandardCharsets.UTF_8));
            StringBuilder b = new StringBuilder();
            for (int i = 0; i < 5; i++) b.append(String.format(Locale.US, "%02x", d[i]));
            return b.toString();
        } catch (Exception e) { return "unknown000"; }
    }

    /* ---------- chipset ---------- */
    static String chipset() {
        String soc = "";
        if (Build.VERSION.SDK_INT >= 31) {
            soc = (Build.SOC_MANUFACTURER + " " + Build.SOC_MODEL).trim();
        }
        String raw = (soc + " " + Build.HARDWARE + " " + Build.BOARD).toLowerCase(Locale.US);
        String known = knownChipset(raw);
        if (known != null) return known;
        if (!soc.isEmpty() && !"unknown unknown".equals(soc.toLowerCase(Locale.US))) return sanitize(soc);
        return sanitize(Build.MANUFACTURER + " " + Build.MODEL);
    }

    /* Kode SoC yang dikenal -> nama ramah. Hanya pemetaan yang yakin. */
    static String knownChipset(String rawLower) {
        if (rawLower.contains("ums9230")) return "Unisoc T612";
        if (rawLower.contains("ums9620")) return "Unisoc T820";
        if (rawLower.contains("ums512")) return "Unisoc T610";
        if (rawLower.contains("mt6769")) return "Helio G80";
        if (rawLower.contains("mt6768")) return "Helio G85";
        if (rawLower.contains("mt6785")) return "Helio G90T";
        if (rawLower.contains("mt6789")) return "Helio G99";
        if (rawLower.contains("mt6833")) return "Dimensity 700";
        if (rawLower.contains("mt6853")) return "Dimensity 800U";
        if (rawLower.contains("sm6225")) return "Snapdragon 680";
        if (rawLower.contains("sm6115")) return "Snapdragon 662";
        if (rawLower.contains("sm6125")) return "Snapdragon 665";
        if (rawLower.contains("sm7150")) return "Snapdragon 730";
        if (rawLower.contains("sm7325")) return "Snapdragon 778G";
        if (rawLower.contains("sm8250")) return "Snapdragon 865";
        return null;
    }

    static String sanitize(String s) {
        if (s == null) return "Unknown";
        String out = s.replaceAll("[^A-Za-z0-9 ._-]", " ").replaceAll("\\s+", " ").trim();
        if (out.isEmpty() || ".".equals(out) || "..".equals(out)) return "Unknown";
        if (out.length() > 48) out = out.substring(0, 48).trim();
        return out;
    }

    /* importer98-vc100 dari versionName "1.00-importer98" + versionCode. */
    static String appVersionFolder(Context c) {
        try {
            PackageInfo pi = c.getPackageManager().getPackageInfo(c.getPackageName(), 0);
            long vc = Build.VERSION.SDK_INT >= 28 ? pi.getLongVersionCode() : pi.versionCode;
            return versionFolder(pi.versionName, vc);
        } catch (Exception e) { return "unknown"; }
    }

    static String versionFolder(String versionName, long versionCode) {
        String v = versionName == null ? "" : versionName;
        /* vc200 fix: endpoint pemilik hanya menerima ^importer\d+-vc\d+$
         * (Code.gs), jadi label tes "1.00-importer196-test" ditolak
         * "invalid app version" dan Kirim log selalu gagal di APK tes.
         * Folder log memakai nomor importer saja: importer196-vc200
         * (vc membedakan dari v196 vc198; stamp di session.log tetap
         * importer196-test vc200). Endpoint tidak diubah. */
        java.util.regex.Matcher m = Pattern.compile("importer(\\d+)").matcher(v);
        if (m.find()) return "importer" + m.group(1) + "-vc" + versionCode;
        return sanitize(v + "-vc" + versionCode);
    }

    /* Alasan gagal yang jelas untuk toast/dialog (bukan cuma "Gagal").
     * Pesan server diteruskan apa adanya di akhir bila tidak dikenal. */
    static String failureReason(Exception e) {
        String m = e == null ? "" : String.valueOf(e.getMessage());
        if (m.contains("no-logs")) return "belum ada log (main dulu sekali)";
        if (m.contains("no-perf")) return "belum ada perf CSV (main dulu sampai masuk game)";
        if (m.contains("bundle-too-large")) return "bundle log terlalu besar (>5 MB)";
        if (m.contains("upload too soon")) return "terlalu cepat, tunggu 1 menit lalu coba lagi";
        if (m.contains("daily upload limit")) return "batas upload harian server tercapai";
        if (m.contains("invalid app version")) return "versi aplikasi ditolak server (" + m + ")";
        if (m.contains("busy")) return "server sibuk, coba lagi";
        if (e instanceof java.net.UnknownHostException
                || e instanceof java.net.ConnectException)
            return "tidak ada koneksi internet";
        if (e instanceof java.net.SocketTimeoutException)
            return "koneksi timeout, coba lagi";
        if (m.startsWith("endpoint")) return "server: " + m;
        return m.isEmpty() || "null".equals(m) ? e.getClass().getSimpleName() : m;
    }

    static String bundleName(String deviceHash, long whenMs) {
        String ts = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date(whenMs));
        return "logs-" + deviceHash + "-" + ts + ".zip";
    }

    /* Bundle lama milik HP yang sama = nama logs-<hash>-*.zip selain file baru. */
    static boolean isOlderBundleOf(String name, String deviceHash, String newName) {
        return name != null && name.startsWith("logs-" + deviceHash + "-")
                && name.endsWith(".zip") && !name.equals(newName);
    }

    /* ---------- bundle ---------- */
    static File buildBundle(Context c, File dataDir, String settingsSummary) throws IOException {
        String hash = deviceHash(c);
        String name = bundleName(hash, System.currentTimeMillis());
        File out = new File(c.getCacheDir(), name);
        List<File> perfs = latestPerfs(dataDir);
        File session = new File(dataDir, "session.log");
        File sessionPrev = new File(dataDir, "session.prev.log");
        File fulllog = new File(dataDir, "fulllog.log");
        File fulllogPrev = new File(dataDir, "fulllog.prev.log");
        boolean hasLog = session.isFile() || sessionPrev.isFile()
                || fulllog.isFile() || fulllogPrev.isFile();
        if (!hasLog) throw new IOException("no-logs");
        if (perfs.isEmpty()) throw new IOException("no-perf");   // endpoint mewajibkan perf CSV
        // vc217: shader recipes (hashes + draw state only, no game bytes) so
        // a shipped set can be merged for every phone, not just this one.
        File recipes = new File(dataDir, "shader_cache/recipes.txt");
        long recipesBytes = recipes.isFile() && recipes.length() > 0
                && recipes.length() < 2_000_000 ? recipes.length() : 0;
        long perfBytes = 0;
        for (File perf : perfs) perfBytes += perf.length();
        // vc242 PGO-use bukan build rekam: profraw vc241 lama di HP
        // sengaja TIDAK ikut bundle (431 MB, menggagalkan Kirim log).
        BundlePlan plan = new BundlePlan(
                lengthOf(session), lengthOf(sessionPrev),
                lengthOf(fulllog), lengthOf(fulllogPrev), recipesBytes);
        /* Perf + metadata tidak dipotong; log yang menyesuaikan diri
         * supaya total isi tidak melewati anggaran endpoint. */
        long planned = plan.totalTailBytes() + (plan.recipes ? recipesBytes : 0)
                + perfBytes + 4096;
        if (planned > UNZIPPED_BUDGET_BYTES) plan.shrink(planned - UNZIPPED_BUDGET_BYTES);
        /* Tulis, ukur zip sungguhan, potong, tulis ulang. Kompresi teks
         * log tidak bisa ditebak dari ukuran mentah, jadi batas 5 MiB
         * ditegakkan pada hasil akhir, bukan perkiraan: fulllog tidak
         * pernah jadi alasan bundle ditolak selama sisa bundle (perf +
         * metadata) sendiri muat. Paling buruk fulllog tinggal penanda
         * "tidak disertakan" dan metadata mencatat ukuran aslinya. */
        for (int attempt = 0; attempt < 8; attempt++) {
            long unzipped = writeBundle(out, c, dataDir, settingsSummary, hash,
                    session, sessionPrev, fulllog, fulllogPrev, recipes, perfs, plan);
            if (out.length() <= MAX_BUNDLE_BYTES && unzipped <= MAX_UNZIPPED_BYTES)
                return out;
            if (!plan.shrink(rawCutNeeded(out.length(), unzipped))) break;
        }
        out.delete();
        throw new IOException("bundle-too-large");
    }

    private static long lengthOf(File f) { return f.isFile() ? f.length() : 0; }

    /* Berapa byte mentah yang harus dipotong dari rencana log supaya
     * percobaan berikutnya muat. Rasio isi/zip hasil percobaan ini
     * dipakai sebagai taksiran kompresi, plus margin; minimal 10%
     * isi supaya selalu ada kemajuan dan loop pasti berhenti. */
    static long rawCutNeeded(long zipBytes, long unzippedBytes) {
        long cut = Math.max(262_144L, unzippedBytes / 10);
        if (zipBytes > MAX_BUNDLE_BYTES) {
            double ratio = Math.max(1.0,
                    (double) unzippedBytes / Math.max(1L, zipBytes));
            cut = Math.max(cut, (long) Math.ceil(
                    (zipBytes - MAX_BUNDLE_BYTES) * ratio * 1.15) + 65_536L);
        }
        if (unzippedBytes > MAX_UNZIPPED_BYTES)
            cut = Math.max(cut, unzippedBytes - MAX_UNZIPPED_BYTES + 65_536L);
        return cut;
    }

    /* Field metadata fulllog: ada/tidak, ukuran asli, byte ekor yang
     * disertakan pada rencana ini, dan apakah dipotong. */
    static java.util.Map<String, Object> fulllogMetadata(
            File fulllog, long fulllogIncluded, File fulllogPrev, long fulllogPrevIncluded) {
        java.util.Map<String, Object> m = new java.util.LinkedHashMap<>();
        m.put("fulllogPresent", fulllog.isFile());
        m.put("fulllogBytes", lengthOf(fulllog));
        m.put("fulllogIncludedTailBytes", fulllog.isFile() ? fulllogIncluded : 0L);
        m.put("fulllogTruncated", fulllog.isFile() && fulllogIncluded < fulllog.length());
        m.put("fulllogPrevPresent", fulllogPrev.isFile());
        m.put("fulllogPrevBytes", lengthOf(fulllogPrev));
        m.put("fulllogPrevIncludedTailBytes", fulllogPrev.isFile() ? fulllogPrevIncluded : 0L);
        m.put("fulllogPrevTruncated",
                fulllogPrev.isFile() && fulllogPrevIncluded < fulllogPrev.length());
        return m;
    }

    /* Rencana ekor log satu bundle. shrink() memotong dari yang paling
     * tidak penting: fulllog.prev habis dulu, lalu session.prev,
     * shader-recipes, session.log, dan ekor fulllog terbaru paling
     * akhir dipertahankan (lantai bertahap, terakhir penanda saja). */
    static final class BundlePlan {
        static final int SESSION = 0, SESSION_PREV = 1, FULLLOG = 2, FULLLOG_PREV = 3;
        /* {field, lantai byte} berurutan; field -1 = shader-recipes. */
        private static final long[][] SHRINK_STAGES = {
                {FULLLOG_PREV, 0},
                {SESSION_PREV, 128_000},
                {-1, 0},
                {SESSION, 1_000_000},
                {FULLLOG, 2_000_000},
                {SESSION_PREV, 0},
                {SESSION, 256_000},
                {FULLLOG, 512_000},
                {SESSION, 64_000},
                {FULLLOG, 128_000},
                {SESSION, 0},
                {FULLLOG, 0},
        };
        final long[] tail = new long[4];
        boolean recipes;
        final long recipesBytes;

        BundlePlan(long sessionLen, long sessionPrevLen,
                   long fulllogLen, long fulllogPrevLen, long recipesBytes) {
            tail[SESSION] = Math.min(sessionLen, SESSION_TAIL_BYTES);
            tail[SESSION_PREV] = Math.min(sessionPrevLen, SESSION_TAIL_BYTES);
            tail[FULLLOG] = Math.min(fulllogLen, FULLLOG_TAIL_BYTES);
            tail[FULLLOG_PREV] = Math.min(fulllogPrevLen, FULLLOG_PREV_TAIL_BYTES);
            this.recipesBytes = recipesBytes;
            this.recipes = recipesBytes > 0;
        }

        long totalTailBytes() {
            long total = 0;
            for (long t : tail) total += t;
            return total;
        }

        /* Potong total ~cut byte mentah. Mengembalikan false bila sudah
         * tidak ada yang bisa dipotong (semua log penanda saja). */
        boolean shrink(long cut) {
            if (cut <= 0) return false;
            long remaining = cut;
            boolean changed = false;
            for (long[] stage : SHRINK_STAGES) {
                if (remaining <= 0) break;
                int field = (int) stage[0];
                if (field < 0) {
                    /* Recipes dibuang utuh hanya bila potongan yang
                     * dibutuhkan memang besar; untuk kelebihan kecil
                     * lebih baik memangkas ekor log sedikit. Bila
                     * tahap lain habis, recipes tetap dibuang di bawah. */
                    if (recipes && remaining >= Math.max(1L, recipesBytes / 2)) {
                        recipes = false;
                        remaining -= recipesBytes;
                        changed = true;
                    }
                    continue;
                }
                long floor = stage[1];
                if (tail[field] > floor) {
                    long take = Math.min(remaining, tail[field] - floor);
                    tail[field] -= take;
                    remaining -= take;
                    changed = true;
                }
            }
            if (remaining > 0 && recipes) {
                recipes = false;
                changed = true;
            }
            return changed;
        }
    }

    /* Tulis satu bundle sesuai rencana; kembalikan total byte isi
     * (sebelum kompresi) untuk cek batas unzipped endpoint. */
    private static long writeBundle(File out, Context c, File dataDir, String settingsSummary,
                                    String hash, File session, File sessionPrev,
                                    File fulllog, File fulllogPrev, File recipes,
                                    List<File> perfs, BundlePlan plan) throws IOException {
        long unzipped = 0;
        try (ZipOutputStream zip = new ZipOutputStream(new FileOutputStream(out))) {
            JSONObject meta = new JSONObject();
            try {
                meta.put("chipset", chipset());
                meta.put("deviceModel", Build.MANUFACTURER + " " + Build.MODEL);
                meta.put("android", Build.VERSION.RELEASE);
                meta.put("api", Build.VERSION.SDK_INT);
                meta.put("gpu", gpuFromLog(session));
                meta.put("appVersion", appVersionFolder(c));
                meta.put("deviceHash", hash);
                meta.put("timestamp", new SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ssZ", Locale.US)
                        .format(new Date()));
                meta.put("settings", settingsSummary == null ? "" : settingsSummary);
                for (java.util.Map.Entry<String, Object> e : fulllogMetadata(
                        fulllog, plan.tail[BundlePlan.FULLLOG],
                        fulllogPrev, plan.tail[BundlePlan.FULLLOG_PREV]).entrySet())
                    meta.put(e.getKey(), e.getValue());
            } catch (Exception ignored) { }
            zip.putNextEntry(new ZipEntry("metadata.json"));
            String metaText; try { metaText = meta.toString(2); } catch (Exception e) { metaText = "{}"; }
            byte[] metaBytes = metaText.getBytes(StandardCharsets.UTF_8);
            zip.write(metaBytes);
            unzipped += metaBytes.length;
            zip.closeEntry();
            String dataPath = dataDir.getAbsolutePath();
            String internal = c.getDataDir().getAbsolutePath();
            if (session.isFile()) unzipped += writeSanitizedLog(zip, session, "session.log",
                    dataPath, internal, plan.tail[BundlePlan.SESSION]);
            if (sessionPrev.isFile()) unzipped += writeSanitizedLog(zip, sessionPrev,
                    "session.prev.log", dataPath, internal, plan.tail[BundlePlan.SESSION_PREV]);
            if (fulllog.isFile()) unzipped += writeSanitizedLog(zip, fulllog, "fulllog.log",
                    dataPath, internal, plan.tail[BundlePlan.FULLLOG]);
            if (fulllogPrev.isFile()) unzipped += writeSanitizedLog(zip, fulllogPrev,
                    "fulllog.prev.log", dataPath, internal, plan.tail[BundlePlan.FULLLOG_PREV]);
            if (plan.recipes && recipes.isFile()) {
                ZipEntry e = new ZipEntry("shader-recipes.txt");
                e.setTime(recipes.lastModified());
                zip.putNextEntry(e);
                try (InputStream in = new FileInputStream(recipes)) { unzipped += copy(in, zip); }
                zip.closeEntry();
            }
            for (File perf : perfs) {
                ZipEntry e = new ZipEntry(perf.getName());   // flat: protokol endpoint
                e.setTime(perf.lastModified());
                zip.putNextEntry(e);
                try (InputStream in = new FileInputStream(perf)) { unzipped += copy(in, zip); }
                zip.closeEntry();
            }
        }
        return unzipped;
    }

    static List<File> latestPerfs(File dataDir) {
        File dir = new File(dataDir, "perflog");
        File[] files = dir.listFiles((d, n) -> n.startsWith("perf-") && n.endsWith(".csv"));
        List<File> out = new ArrayList<>();
        if (files == null) return out;
        Arrays.sort(files, (a, b) -> Long.compare(b.lastModified(), a.lastModified()));
        for (int i = 0; i < Math.min(MAX_PERF, files.length); i++) out.add(files[i]);
        return out;
    }

    /* Sanitasi satu baris log: path absolut folder data -> ~ dan nilai
     * identitas (open_psid/online_id/np_*) dibuang. Sama untuk
     * session.log dan fulllog. */
    static String sanitizeLogLine(String line, String dataPath, String internalPath) {
        if (dataPath != null && !dataPath.isEmpty()) line = line.replace(dataPath, "~");
        if (internalPath != null && !internalPath.isEmpty())
            line = line.replace(internalPath, "~");
        return IDENTITY.matcher(line).replaceFirst("$1<removed>");
    }

    /* Tulis ekor tailBytes terakhir log yang sudah disanitasi.
     * Dipotong -> penanda jelas di baris pertama (ukuran asli +
     * berapa byte ekor yang diambil); tailBytes 0 -> penanda saja,
     * supaya pembaca tahu file-nya ada tapi tidak muat di bundle.
     * Kembalikan byte isi yang ditulis. */
    static long writeSanitizedLog(ZipOutputStream zip, File log, String entry,
                                  String dataPath, String internalPath,
                                  long tailBytes) throws IOException {
        ZipEntry e = new ZipEntry(entry);
        e.setTime(log.lastModified());
        zip.putNextEntry(e);
        long written = 0;
        long length = log.length();
        if (tailBytes <= 0 && length > 0) {
            byte[] marker = ("[" + entry + " tidak disertakan di bundle: ukuran asli "
                    + length + " byte, batas bundle 5 MB; lihat metadata.json]\n")
                    .getBytes(StandardCharsets.UTF_8);
            zip.write(marker);
            zip.closeEntry();
            return marker.length;
        }
        long skip = length - tailBytes;
        if (skip > 0) {
            byte[] marker = ("[" + entry + " dipotong: diambil dari " + tailBytes
                    + " byte terakhir dari " + length
                    + " byte; bagian awal tidak disertakan]\n")
                    .getBytes(StandardCharsets.UTF_8);
            zip.write(marker);
            written += marker.length;
        }
        try (FileInputStream fis = new FileInputStream(log)) {
            if (skip > 0) fis.getChannel().position(skip);
            BufferedReader r = new BufferedReader(new InputStreamReader(
                    fis, StandardCharsets.UTF_8));
            if (skip > 0) r.readLine();   // buang baris parsial pertama
            for (String line; (line = r.readLine()) != null; ) {
                byte[] bytes = sanitizeLogLine(line, dataPath, internalPath)
                        .getBytes(StandardCharsets.UTF_8);
                zip.write(bytes);
                zip.write('\n');
                written += bytes.length + 1;
            }
        }
        zip.closeEntry();
        return written;
    }

    /* Nama GPU dari baris vulkan di session.log bila ada. */
    static String gpuFromLog(File log) {
        if (!log.isFile()) return "";
        try (BufferedReader r = new BufferedReader(new InputStreamReader(
                new FileInputStream(log), StandardCharsets.UTF_8))) {
            for (String line; (line = r.readLine()) != null; ) {
                int i = line.indexOf("Mali-");
                if (i >= 0) {
                    String tail = line.substring(i);
                    int end = tail.indexOf(' ');
                    return end > 0 ? tail.substring(0, end) : tail;
                }
            }
        } catch (IOException ignored) { }
        return "";
    }

    private static long copy(InputStream in, OutputStream out) throws IOException {
        byte[] buf = new byte[64 << 10];
        long total = 0;
        for (int n; (n = in.read(buf)) > 0; ) { out.write(buf, 0, n); total += n; }
        return total;
    }

    /* ---------- jalur endpoint pemilik ---------- */
    static Result uploadViaEndpoint(Context c, File bundle) throws IOException {
        if (!endpointConfigured()) throw new IOException("endpoint-not-configured");
        byte[] bytes = readAll(bundle);
        JSONObject body = new JSONObject();
        try {
            body.put("deviceSecret", deviceSecret(c));
            body.put("chipset", chipset());
            body.put("version", appVersionFolder(c));
            body.put("zipBase64", Base64.encodeToString(bytes, Base64.NO_WRAP));
        } catch (Exception e) { throw new IOException("encode", e); }
        HttpURLConnection conn = (HttpURLConnection) new URL(LOG_UPLOAD_ENDPOINT_URL).openConnection();
        conn.setConnectTimeout(20000);
        conn.setReadTimeout(120000);
        conn.setRequestMethod("POST");
        conn.setDoOutput(true);
        conn.setRequestProperty("Content-Type", "application/json");
        try (OutputStream out = conn.getOutputStream()) {
            out.write(body.toString().getBytes(StandardCharsets.UTF_8));
        }
        int code = conn.getResponseCode();
        InputStream respStream = code >= 200 && code < 300
                ? conn.getInputStream() : conn.getErrorStream();
        String resp = respStream == null ? "" : readAll(respStream);
        if (code < 200 || code >= 300)
            throw new IOException("endpoint HTTP " + code
                    + (resp.isEmpty() ? "" : ": " + resp.substring(0, Math.min(160, resp.length()))));
        try {
            JSONObject r = new JSONObject(resp);
            if (!r.optBoolean("ok", false)) throw new IOException("endpoint: " + r.optString("error", resp));
            String path = "logs/" + r.optString("chipset", chipset()) + "/"
                    + r.optString("version", appVersionFolder(c)) + "/"
                    + r.optString("fileName", bundle.getName());
            return new Result(path, r.optInt("replaced", 0), true);
        } catch (IOException e) { throw e; }
        catch (Exception e) { throw new IOException("endpoint response: " + resp, e); }
    }

    private static byte[] readAll(File f) throws IOException {
        try (InputStream in = new FileInputStream(f)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            copy(in, out);
            return out.toByteArray();
        }
    }

    private static String readAll(InputStream in) throws IOException {
        if (in == null) return "";
        try (InputStream s = in) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            copy(s, out);
            return out.toString("UTF-8");
        }
    }

    /* ---------- fallback SAF (akun pemilik/writer) ---------- */
    static Uri savedTree(Context c) {
        String s = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString("tree_uri", null);
        return s == null ? null : Uri.parse(s);
    }

    static void saveTree(Context c, Uri tree) {
        c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
                .putString("tree_uri", tree.toString()).apply();
    }

    static Result uploadViaSaf(Context c, Uri tree, File bundle) throws IOException {
        ContentResolver resolver = c.getContentResolver();
        String rootId = DocumentsContract.getTreeDocumentId(tree);
        Uri root = DocumentsContract.buildDocumentUriUsingTree(tree, rootId);
        String chip = chipset();
        String ver = appVersionFolder(c);
        Uri chipDir = findOrCreateDir(resolver, tree, root, chip);
        Uri verDir = findOrCreateDir(resolver, tree, chipDir, ver);
        Uri doc = DocumentsContract.createDocument(resolver, verDir,
                "application/zip", bundle.getName());
        if (doc == null) throw new IOException("createDocument failed");
        try (OutputStream out = resolver.openOutputStream(doc, "w");
             InputStream in = new FileInputStream(bundle)) {
            if (out == null) throw new IOException("no output stream");
            copy(in, out);
        } catch (IOException | RuntimeException e) {
            try { DocumentsContract.deleteDocument(resolver, doc); } catch (Exception ignored) { }
            throw e instanceof IOException ? (IOException) e : new IOException(e);
        }
        /* Baru sesudah upload sukses: hapus bundle lama HP yang sama. */
        int deleted = 0;
        String hash = deviceHash(c);
        for (String[] child : listChildren(resolver, tree, verDir)) {
            if (isOlderBundleOf(child[1], hash, bundle.getName())) {
                try {
                    Uri old = DocumentsContract.buildDocumentUriUsingTree(tree, child[0]);
                    if (DocumentsContract.deleteDocument(resolver, old)) deleted++;
                } catch (Exception ignored) { }
            }
        }
        return new Result("logs/" + chip + "/" + ver + "/" + bundle.getName(), deleted, false);
    }

    private static Uri findOrCreateDir(ContentResolver resolver, Uri tree, Uri parent, String name)
            throws IOException {
        for (String[] child : listChildren(resolver, tree, parent)) {
            if (name.equals(child[1]) && DocumentsContract.Document.MIME_TYPE_DIR.equals(child[2])) {
                return DocumentsContract.buildDocumentUriUsingTree(tree, child[0]);
            }
        }
        Uri dir = DocumentsContract.createDocument(resolver, parent,
                DocumentsContract.Document.MIME_TYPE_DIR, name);
        if (dir == null) throw new IOException("cannot create folder " + name);
        return dir;
    }

    /* {documentId, displayName, mimeType} */
    private static List<String[]> listChildren(ContentResolver resolver, Uri tree, Uri parent)
            throws IOException {
        String parentId = DocumentsContract.getDocumentId(parent);
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, parentId);
        List<String[]> out = new ArrayList<>();
        String[] cols = {DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE};
        try (Cursor cur = resolver.query(children, cols, null, null, null)) {
            if (cur == null) return out;
            while (cur.moveToNext()) {
                out.add(new String[] {cur.getString(0), cur.getString(1), cur.getString(2)});
            }
        }
        return out;
    }

    static Intent openTreeIntent() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
                | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        return i;
    }
}
