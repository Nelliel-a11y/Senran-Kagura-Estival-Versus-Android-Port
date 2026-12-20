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
 *    Google di APK. Endpoint pemilik dikonfigurasi lewat LOG_UPLOAD_ENDPOINT_URL di bawah;
 *    di source publik ini kosong (placeholder), jadi jalur SAF yang dipakai.
 *  - Fallback pemilik: SAF ACTION_OPEN_DOCUMENT_TREE ke folder logs
 *    (hanya akun pemilik/writer yang bisa), izin URI persisten, subfolder
 *    chipset/versi dibuat via DocumentsContract, bundle lama se-HP
 *    dihapus sesudah upload baru sukses.
 *
 * Bundle: metadata.json + session.log + session.prev.log (disanitasi
 * seperti DiagnosticsExport) + perf CSV terbaru (maks 2) dari perflog/.
 * Tanpa data game/PKG/work.bin/save/kredensial. Device hash = ID acak
 * app-private (bukan IMEI/serial/Android ID), di-hash SHA-256 10 hex. */
final class LogUpload {
    /* Endpoint upload log pemilik (mis. Google Apps Script web app).
     * Kosong = upload otomatis nonaktif, Kirim log memakai SAF/manual.
     * Jangan commit URL endpoint privatmu ke repository. */
    static final String LOG_UPLOAD_ENDPOINT_URL = "";  // placeholder: isi endpoint milikmu sendiri untuk mengaktifkan upload otomatis
    static final String LOGS_FOLDER_URL = "";  // placeholder: URL folder log milikmu sendiri (opsional)

    private static final String PREFS = "log_upload";
    private static final Pattern IDENTITY =
            Pattern.compile("^([ \\t]*(?:open_psid|online_id|np_[a-z_]*)[ \\t]*=[ \\t]*).*$");
    private static final int MAX_PERF = 2;
    private static final long MAX_BUNDLE_BYTES = 5L << 20;   // batas endpoint pemilik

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
        int i = v.indexOf("importer");
        String base = i >= 0 ? v.substring(i) : sanitize(v);
        return sanitize(base + "-vc" + versionCode);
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
        boolean hasLog = new File(dataDir, "session.log").isFile()
                || new File(dataDir, "session.prev.log").isFile();
        if (!hasLog) throw new IOException("no-logs");
        if (perfs.isEmpty()) throw new IOException("no-perf");   // endpoint mewajibkan perf CSV
        try (ZipOutputStream zip = new ZipOutputStream(new FileOutputStream(out))) {
            JSONObject meta = new JSONObject();
            try {
                meta.put("chipset", chipset());
                meta.put("deviceModel", Build.MANUFACTURER + " " + Build.MODEL);
                meta.put("android", Build.VERSION.RELEASE);
                meta.put("api", Build.VERSION.SDK_INT);
                meta.put("gpu", gpuFromLog(new File(dataDir, "session.log")));
                meta.put("appVersion", appVersionFolder(c));
                meta.put("deviceHash", hash);
                meta.put("timestamp", new SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ssZ", Locale.US)
                        .format(new Date()));
                meta.put("settings", settingsSummary == null ? "" : settingsSummary);
            } catch (Exception ignored) { }
            zip.putNextEntry(new ZipEntry("metadata.json"));
            String metaText; try { metaText = meta.toString(2); } catch (Exception e) { metaText = "{}"; }
            zip.write(metaText.getBytes(StandardCharsets.UTF_8));
            zip.closeEntry();
            for (String logName : new String[] {"session.log", "session.prev.log"}) {
                File log = new File(dataDir, logName);
                if (log.isFile()) writeSanitizedLog(zip, log, logName, c, dataDir);
            }
            for (File perf : perfs) {
                ZipEntry e = new ZipEntry(perf.getName());   // flat: protokol endpoint
                e.setTime(perf.lastModified());
                zip.putNextEntry(e);
                try (InputStream in = new FileInputStream(perf)) { copy(in, zip); }
                zip.closeEntry();
            }
        }
        if (out.length() > MAX_BUNDLE_BYTES) { out.delete(); throw new IOException("bundle-too-large"); }
        return out;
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

    private static void writeSanitizedLog(ZipOutputStream zip, File log, String entry,
                                          Context c, File dataDir) throws IOException {
        ZipEntry e = new ZipEntry(entry);
        e.setTime(log.lastModified());
        zip.putNextEntry(e);
        String dataPath = dataDir.getAbsolutePath();
        String internal = c.getDataDir().getAbsolutePath();
        try (BufferedReader r = new BufferedReader(new InputStreamReader(
                new FileInputStream(log), StandardCharsets.UTF_8))) {
            for (String line; (line = r.readLine()) != null; ) {
                line = line.replace(dataPath, "~").replace(internal, "~");
                line = IDENTITY.matcher(line).replaceFirst("$1<removed>");
                zip.write(line.getBytes(StandardCharsets.UTF_8));
                zip.write('\n');
            }
        }
        zip.closeEntry();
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

    private static void copy(InputStream in, OutputStream out) throws IOException {
        byte[] buf = new byte[64 << 10];
        for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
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
        String resp = readAll(conn.getInputStream());
        if (code < 200 || code >= 300) throw new IOException("endpoint HTTP " + code);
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
