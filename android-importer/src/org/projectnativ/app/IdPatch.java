/* Patch Bahasa Indonesia (importer v46): menerapkan/mengembalikan patch bahasa
 * ke file game yang sudah diimport (fs/app0) secara in-place dan reversibel.
 *
 * Paket patch (assets APK):
 *   id-patch/manifest.json  {schema:2, patch_id, patch_version,
 *                            target:{files:[{path,size_original,sha256_original,
 *                                             size_applied,sha256_applied}]},
 *                            counts:{...}, ops:[...]}
 *   id-patch/delta.bin.gz   blob byte; blob_offset di ops menunjuk ke delta.bin
 *                            hasil dekompresi.
 * Ops:
 *   xor    {type,file,offset,length,blob_offset,component}
 *          byte file di-XOR dengan blob (reversibel dengan XOR yang sama)
 *   append {type,file,blob_offset,length,component}
 *          blob ditulis mulai EOF asli (size_original), berurutan per file
 *   set    {type,file,offset,length,blob_offset,original_b64,component}
 *          byte file ditimpa blob; original_b64 = byte asli untuk rollback
 * Urutan apply:    xor -> append -> set (set file .bin paling akhir).
 * Urutan rollback: set-original -> truncate file append ke size_original -> xor lagi.
 * Sesudah apply/rollback semua file target diverifikasi SHA-256 streaming
 * terhadap manifest.
 *
 * Jurnal: fs/id-patch-state/state.json (di luar app0, jadi selamat dari
 * reimport PKG) dengan phase applying/applied/rolling-back/en. XOR tidak
 * idempoten, jadi jurnal juga mencatat progres XOR per batch beserta hash
 * region sebelum/sesudah batch yang sedang jalan: bila aplikasi mati di
 * tengah apply/rollback, launcher berikutnya bisa menentukan persis unit
 * XOR mana yang sudah berubah dan menyelesaikan rollback ke English.
 * Recovery saat launcher start: phase applying -> rollback ke EN;
 * phase rolling-back -> selesaikan rollback.
 *
 * Kelas ini generik (tanpa dependensi Android): manifest/delta disuplai
 * sebagai stream oleh pemanggil, jadi bisa diuji di JVM biasa. */
package org.projectnativ.app;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Base64;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.zip.GZIPInputStream;

final class IdPatch {
    interface StreamSupplier { InputStream open() throws Exception; }
    interface Progress { void onProgress(long doneBytes, long totalBytes, String stage); }

    static final class PatchException extends Exception {
        PatchException(String message) { super(message); }
        PatchException(String message, Throwable cause) { super(message, cause); }
    }

    static final class TargetFile {
        String path;
        long sizeOriginal, sizeApplied;
        String shaOriginal, shaApplied;
    }

    static final class Op {
        String type, file, component = "";
        long offset, length, blobOffset;
        String originalB64;
    }

    static final class Manifest {
        String patchId, patchVersion;
        final List<TargetFile> files = new ArrayList<>();
        final Map<String, TargetFile> byPath = new LinkedHashMap<>();
        final List<Op> xorOps = new ArrayList<>();
        final List<Op> appendOps = new ArrayList<>();
        final List<Op> setOps = new ArrayList<>();      // urutan apply (bin terakhir)
        Map<String, Object> counts = Collections.emptyMap();
        long xorBytes, appendBytes, setBytes;
        boolean xorOverlap;
    }

    static final class Status {
        boolean available;              // manifest patch bisa dibaca
        String phase = "unknown";       // en | applied | applying | rolling-back | unknown
        boolean recoveryNeeded;
        boolean sizesOriginal, sizesApplied;
        String patchId = "", patchVersion = "", statePatchVersion = "";
        String detail = "";
        boolean isApplied() { return "applied".equals(phase); }
        boolean isEnglish() { return "en".equals(phase); }
    }

    /* Satu potong region XOR (op besar dipecah <=256 KB) supaya batch jurnal
     * dan memori terbatas. offset/blobOffset absolut. */
    private static final class Unit {
        final int opIndex;
        final long offset, length, blobOffset;
        Unit(int opIndex, long offset, long length, long blobOffset) {
            this.opIndex = opIndex; this.offset = offset;
            this.length = length; this.blobOffset = blobOffset;
        }
    }

    private static final class Journal {
        String phase = "en";
        String patchId = "", patchVersion = "";
        String queueMode = "all";       // all | all-reverse | list
        List<Unit> queue;               // hanya untuk queueMode=list
        long xorDone;                   // unit terkonfirmasi selesai (sebelum batch berjalan)
        long batchStart = -1, batchEnd = -1;
        List<String> batchBefore, batchAfter;
        String note = "";
    }

    private static final long UNIT_MAX = 256L << 10;
    private static final long BATCH_MAX_BYTES = 512L << 10;
    private static final int BATCH_MAX_UNITS = 128;

    /* Kunci proses: activity yang dibuat ulang di tengah patch tidak boleh
     * menjalankan recovery bersamaan dengan apply/rollback yang masih jalan. */
    private static final Object LOCK = new Object();
    private final File fsDir;
    private final File app0Dir;
    private final File stateDir;
    private final StreamSupplier manifestSource;
    private final StreamSupplier deltaSource;
    private Manifest manifest;
    private RandomAccessFile deltaRaf;
    private long deltaLength = -1;
    private final Map<String, RandomAccessFile> rafCache = new HashMap<>();

    IdPatch(File fsDir, StreamSupplier manifestSource, StreamSupplier deltaSource) {
        this.fsDir = fsDir;
        this.app0Dir = new File(fsDir, "app0");
        this.stateDir = new File(fsDir, "id-patch-state");
        this.manifestSource = manifestSource;
        this.deltaSource = deltaSource;
    }

    // ------------------------------------------------------------------
    // Manifest
    // ------------------------------------------------------------------

    synchronized Manifest manifest() throws Exception {
        if (manifest != null) return manifest;
        byte[] raw;
        try (InputStream in = manifestSource.open()) {
            if (in == null) throw new PatchException("manifest patch tidak ditemukan di APK");
            raw = readAll(in, 256L << 20);
        }
        Object parsed = Json.parse(new String(raw, StandardCharsets.UTF_8));
        Map<String, Object> root = asObject(parsed, "manifest");
        long schema = asLong(root.get("schema"), -1);
        if (schema != 2) throw new PatchException("schema manifest patch " + schema + " tidak didukung (butuh 2)");
        Manifest m = new Manifest();
        m.patchId = asString(root.get("patch_id"), "");
        m.patchVersion = asString(root.get("patch_version"), "");
        if (m.patchId.isEmpty() || m.patchVersion.isEmpty())
            throw new PatchException("manifest patch tanpa patch_id/patch_version");
        if (root.get("counts") instanceof Map) m.counts = asObject(root.get("counts"), "counts");
        Map<String, Object> target = asObject(root.get("target"), "target");
        for (Object fo : asArray(target.get("files"), "target.files")) {
            Map<String, Object> f = asObject(fo, "target.files[]");
            TargetFile tf = new TargetFile();
            tf.path = asString(f.get("path"), "");
            checkSafePath(tf.path);
            tf.sizeOriginal = asLong(f.get("size_original"), -1);
            tf.sizeApplied = asLong(f.get("size_applied"), -1);
            tf.shaOriginal = asString(f.get("sha256_original"), "").toLowerCase();
            tf.shaApplied = asString(f.get("sha256_applied"), "").toLowerCase();
            if (tf.sizeOriginal < 0 || tf.sizeApplied < tf.sizeOriginal)
                throw new PatchException("ukuran file tidak valid di manifest: " + tf.path);
            if (!isSha256(tf.shaOriginal) || !isSha256(tf.shaApplied))
                throw new PatchException("sha256 tidak valid di manifest: " + tf.path);
            if (m.byPath.put(tf.path, tf) != null)
                throw new PatchException("file target duplikat di manifest: " + tf.path);
            m.files.add(tf);
        }
        if (m.files.isEmpty()) throw new PatchException("manifest patch tanpa file target");
        Map<String, Long> appendTotals = new HashMap<>();
        for (Object oo : asArray(root.get("ops"), "ops")) {
            Map<String, Object> o = asObject(oo, "ops[]");
            Op op = new Op();
            op.type = asString(o.get("type"), "");
            op.file = asString(o.get("file"), "");
            op.component = asString(o.get("component"), "");
            op.offset = asLong(o.get("offset"), 0);
            op.length = asLong(o.get("length"), -1);
            op.blobOffset = asLong(o.get("blob_offset"), -1);
            op.originalB64 = asString(o.get("original_b64"), null);
            TargetFile tf = m.byPath.get(op.file);
            if (tf == null) throw new PatchException("op patch untuk file di luar target: " + op.file);
            if (op.length < 0 || op.blobOffset < 0)
                throw new PatchException("op patch tanpa length/blob_offset valid: " + op.type + " " + op.file);
            if (op.length == 0) continue;
            switch (op.type) {
                case "xor":
                    if (op.offset < 0 || op.offset + op.length > tf.sizeOriginal)
                        throw new PatchException("op xor di luar file asli: " + op.file + " @" + op.offset);
                    m.xorOps.add(op); m.xorBytes += op.length;
                    break;
                case "append":
                    m.appendOps.add(op); m.appendBytes += op.length;
                    appendTotals.merge(op.file, op.length, Long::sum);
                    break;
                case "set":
                    if (op.offset < 0 || op.offset + op.length > Math.max(tf.sizeOriginal, tf.sizeApplied))
                        throw new PatchException("op set di luar file: " + op.file + " @" + op.offset);
                    if (op.originalB64 == null)
                        throw new PatchException("op set tanpa original_b64: " + op.file + " @" + op.offset);
                    m.setOps.add(op); m.setBytes += op.length;
                    break;
                default:
                    throw new PatchException("tipe op patch tidak dikenal: " + op.type);
            }
        }
        for (TargetFile tf : m.files) {
            long appended = appendTotals.getOrDefault(tf.path, 0L);
            if (appended != tf.sizeApplied - tf.sizeOriginal)
                throw new PatchException("total append tidak sama selisih ukuran untuk " + tf.path
                        + " (" + appended + " vs " + (tf.sizeApplied - tf.sizeOriginal) + ")");
        }
        // set: file .bin (atau component bin) paling akhir, urutan lain stabil.
        m.setOps.sort(Comparator.comparingInt(op -> isBin(op) ? 1 : 0));
        m.xorOverlap = hasXorOverlap(m.xorOps);
        manifest = m;
        return m;
    }

    private static boolean isBin(Op op) {
        return op.file.toLowerCase().endsWith(".bin")
                || "bin".equalsIgnoreCase(op.component);
    }

    private static boolean hasXorOverlap(List<Op> ops) {
        Map<String, List<Op>> byFile = new HashMap<>();
        for (Op op : ops) byFile.computeIfAbsent(op.file, k -> new ArrayList<>()).add(op);
        for (List<Op> list : byFile.values()) {
            list.sort(Comparator.comparingLong(op -> op.offset));
            long end = -1;
            for (Op op : list) {
                if (op.offset < end) return true;
                end = Math.max(end, op.offset + op.length);
            }
        }
        return false;
    }

    private static void checkSafePath(String path) throws PatchException {
        if (path.isEmpty() || path.startsWith("/") || path.contains("\\"))
            throw new PatchException("path file target tidak aman: " + path);
        for (String seg : path.split("/"))
            if (seg.isEmpty() || seg.equals(".") || seg.equals(".."))
                throw new PatchException("path file target tidak aman: " + path);
    }

    private File targetFile(TargetFile tf) throws IOException {
        File f = new File(app0Dir, tf.path);
        String base = app0Dir.getCanonicalPath() + File.separator;
        if (!f.getCanonicalPath().startsWith(base))
            throw new IOException("path file target keluar app0: " + tf.path);
        return f;
    }

    // ------------------------------------------------------------------
    // Status (state.json + ukuran file; tanpa hashing, aman untuk dialog)
    // ------------------------------------------------------------------

    synchronized Status status() {
        Status s = new Status();
        Journal j = null;
        try { j = readJournal(); } catch (Exception ignored) { }
        if (j != null) s.statePatchVersion = j.patchVersion;
        Manifest m;
        try {
            m = manifest();
        } catch (Exception e) {
            s.available = false;
            s.phase = j != null ? j.phase : "unknown";
            s.recoveryNeeded = "applying".equals(s.phase) || "rolling-back".equals(s.phase);
            s.detail = "Patch Bahasa Indonesia tidak tersedia di APK ini (" + e.getMessage() + ").";
            return s;
        }
        s.available = true;
        s.patchId = m.patchId;
        s.patchVersion = m.patchVersion;
        boolean orig = true, applied = true, missing = false;
        for (TargetFile tf : m.files) {
            File f = new File(app0Dir, tf.path);
            long len = f.isFile() ? f.length() : -1;
            if (len < 0) missing = true;
            if (len != tf.sizeOriginal) orig = false;
            if (len != tf.sizeApplied) applied = false;
        }
        s.sizesOriginal = orig;
        s.sizesApplied = applied;
        String raw = j != null ? j.phase : null;
        if ("applying".equals(raw) || "rolling-back".equals(raw)) {
            s.phase = raw;
            s.recoveryNeeded = true;
            s.detail = "Patch terputus di tengah jalan; rollback ke English akan diselesaikan.";
        } else if (applied && !orig) {
            s.phase = "applied";
        } else if (orig && !applied) {
            s.phase = "en";
        } else if (orig && applied) {
            // Semua ukuran sama sebelum/sesudah patch: jurnal yang menentukan.
            s.phase = "applied".equals(raw) ? "applied" : "en";
        } else {
            s.phase = "unknown";
        }
        if (s.detail.isEmpty()) {
            switch (s.phase) {
                case "applied":
                    s.detail = "Bahasa Indonesia aktif (patch " + m.patchVersion + ").";
                    if (!s.statePatchVersion.isEmpty() && !s.statePatchVersion.equals(m.patchVersion))
                        s.detail += " Terpasang dari patch versi " + s.statePatchVersion + ".";
                    break;
                case "en":
                    s.detail = "English (file game asli). Patch Bahasa Indonesia " + m.patchVersion + " siap dipasang.";
                    break;
                default:
                    s.detail = missing
                            ? "File game belum lengkap; import PKG dulu."
                            : "Ukuran file game tidak cocok dengan file asli maupun patch; "
                                    + "import ulang PKG untuk memulihkan.";
                    break;
            }
        }
        return s;
    }

    /* Cek murah untuk launcher start: hanya baca phase jurnal, tanpa manifest. */
    boolean needsRecovery() {
        try {
            Journal j = readJournal();
            return j != null && ("applying".equals(j.phase) || "rolling-back".equals(j.phase));
        } catch (Exception e) {
            return false;
        }
    }

    // ------------------------------------------------------------------
    // Operasi publik
    // ------------------------------------------------------------------

    void apply(Progress progress) throws Exception {
        synchronized (LOCK) { applyLocked(progress); }
    }

    private void applyLocked(Progress progress) throws Exception {
        try {
            Manifest m = manifest();
            Status s = status();
            if (s.recoveryNeeded) {
                recoverInternal(progress);
                s = status();
            }
            // v49: hanya versi jurnal yang persis sama yang dianggap sudah
            // aktif. Jurnal kosong/versi lama (0.2.0) dengan ukuran applied
            // jatuh ke rollback-otomatis di bawah lalu apply paket baru
            // (0.2.1): ops XOR+set identik antar kedua versi dan selisih
            // delta hanya blob append, jadi rollback memulihkan asli persis.
            if (s.isApplied() && m.patchVersion.equals(s.statePatchVersion)) {
                if (!"applied".equals(journalPhase())) writeJournal(appliedJournal(m));
                report(progress, 1, 1, "Bahasa Indonesia sudah aktif");
                return;
            }
            if (s.isApplied()) {           // versi patch lain terpasang: kembalikan dulu
                rollbackInternal(progress);
                s = status();
            }
            if (!s.sizesOriginal)
                throw new PatchException("file game tidak cocok dengan file asli PCSE00787 v1.00; "
                        + "import ulang PKG dulu, lalu pasang patch lagi");
            prevalidateSetOriginals(m);
            prepareDelta(m);
            checkFreeSpace(m.appendBytes + (16L << 20));
            long total = Math.max(1, m.xorBytes + m.appendBytes + m.setBytes + sumSizes(m, true));
            Journal j = new Journal();
            j.phase = "applying"; j.patchId = m.patchId; j.patchVersion = m.patchVersion;
            j.queueMode = "all"; j.xorDone = 0;
            writeJournal(j);
            try {
                List<Unit> units = allUnits(m);
                executeXor(m, units, j, 0, false, progress, 0, total,
                        "Menerapkan patch Bahasa Indonesia");
                long done = m.xorBytes;
                executeAppend(m, progress, done, total);
                done += m.appendBytes;
                executeSet(m, progress, done, total);
                done += m.setBytes;
                closeRafs();
                verify(m, true, progress, done, total, "Memverifikasi file game");
            } catch (Exception e) {
                String rollbackNote;
                try {
                    closeRafs();
                    recoverInternal(progress);
                    rollbackNote = "File game sudah dikembalikan ke English.";
                } catch (Exception rb) {
                    rollbackNote = "Rollback otomatis juga gagal (" + rb.getMessage()
                            + "); tutup dan buka lagi aplikasi untuk menyelesaikan rollback.";
                }
                throw new PatchException("patch gagal: " + e.getMessage() + " " + rollbackNote, e);
            }
            writeJournal(appliedJournal(m));
            report(progress, total, total, "Bahasa Indonesia aktif");
        } finally {
            closeRafs();
            cleanupDelta();
        }
    }

    void rollback(Progress progress) throws Exception {
        synchronized (LOCK) { rollbackLocked(progress); }
    }

    private void rollbackLocked(Progress progress) throws Exception {
        try {
            rollbackInternal(progress);
        } finally {
            closeRafs();
            cleanupDelta();
        }
    }

    /* Recovery launcher start: applying -> rollback ke EN; rolling-back -> selesaikan. */
    void recover(Progress progress) throws Exception {
        synchronized (LOCK) { recoverLocked(progress); }
    }

    private void recoverLocked(Progress progress) throws Exception {
        try {
            recoverInternal(progress);
        } finally {
            closeRafs();
            cleanupDelta();
        }
    }

    private void rollbackInternal(Progress progress) throws Exception {
        Manifest m = manifest();
        Status s = status();
        if (s.recoveryNeeded) { recoverInternal(progress); return; }
        if (s.sizesOriginal && !s.sizesApplied) {
            writeJournal(enJournal(m));
            report(progress, 1, 1, "English sudah aktif");
            return;
        }
        if (!s.sizesApplied)
            throw new PatchException("file game tidak cocok dengan patch maupun file asli; "
                    + "import ulang PKG untuk memulihkan English");
        prevalidateSetOriginals(m);
        prepareDelta(m);
        Journal j = new Journal();
        j.phase = "rolling-back"; j.patchId = m.patchId; j.patchVersion = m.patchVersion;
        j.queueMode = m.xorOverlap ? "all-reverse" : "all";
        j.xorDone = 0;
        writeJournal(j);
        finishRollback(m, j, progress);
    }

    private void recoverInternal(Progress progress) throws Exception {
        Journal j = readJournal();
        if (j == null) return;
        if (!"applying".equals(j.phase) && !"rolling-back".equals(j.phase)) return;
        Manifest m = manifest();
        if (!app0Dir.isDirectory()) {      // game belum/tidak terimport: patch ikut hilang
            writeJournal(enJournal(m));
            return;
        }
        // Sudah persis file asli (mis. PKG baru saja diimport ulang menimpa
        // app0, atau crash sebelum perubahan apa pun): selesai, jangan XOR.
        if (hashesMatch(m, false, progress)) {
            writeJournal(enJournal(m));
            report(progress, 1, 1, "English aktif");
            return;
        }
        if ("rolling-back".equals(j.phase)) {
            prevalidateSetOriginals(m);
            prepareDelta(m);
            finishRollback(m, j, progress);
            return;
        }
        // phase applying: tentukan unit XOR yang benar-benar sudah berubah.
        List<Unit> units = allUnits(m);
        List<Unit> appliedUnits = new ArrayList<>();
        long confirmed = Math.min(j.xorDone, units.size());
        for (long i = 0; i < confirmed; i++) appliedUnits.add(units.get((int) i));
        if (j.batchStart >= 0 && j.batchBefore != null && j.batchAfter != null) {
            for (long i = j.batchStart; i < Math.min(j.batchEnd, units.size()); i++) {
                int k = (int) (i - j.batchStart);
                if (k >= j.batchBefore.size() || k >= j.batchAfter.size()) break;
                String now = regionHash(m, units.get((int) i));
                if (now.equals(j.batchAfter.get(k))) {
                    appliedUnits.add(units.get((int) i));
                } else if (!now.equals(j.batchBefore.get(k))) {
                    throw new PatchException("file game berubah sebagian di tengah patch ("
                            + m.xorOps.get(units.get((int) i).opIndex).file
                            + "); import ulang PKG untuk memulihkan");
                }
            }
        }
        closeRafs();
        if (m.xorOverlap) Collections.reverse(appliedUnits);
        prevalidateSetOriginals(m);
        prepareDelta(m);
        Journal rb = new Journal();
        rb.phase = "rolling-back"; rb.patchId = m.patchId; rb.patchVersion = m.patchVersion;
        rb.queueMode = "list"; rb.queue = appliedUnits; rb.xorDone = 0;
        rb.note = "recovery dari apply terputus";
        writeJournal(rb);
        finishRollback(m, rb, progress);
    }

    /* set-original -> truncate -> xor sisa antrean -> verifikasi asli -> en.
     * Idempoten untuk set/truncate; progres XOR dari jurnal. Kegagalan
     * meninggalkan phase rolling-back supaya start berikutnya menyelesaikan. */
    private void finishRollback(Manifest m, Journal j, Progress progress) throws Exception {
        List<Unit> units = journalUnits(m, j);
        long xorRemaining = 0;
        for (long i = Math.min(j.xorDone, units.size()); i < units.size(); i++)
            xorRemaining += units.get((int) i).length;
        long total = Math.max(1, m.setBytes + xorRemaining + sumSizes(m, false));
        try {
            executeSetOriginal(m, progress, 0, total);
            executeTruncate(m);
            closeRafs();
            // Region XOR dibaca lagi sesudah set-original/truncate (urutan rollback).
            executeXor(m, units, j, Math.min(j.xorDone, units.size()), j.batchStart >= 0,
                    progress, m.setBytes, total, "Mengembalikan bahasa Inggris");
            closeRafs();
            verify(m, false, progress, m.setBytes + xorRemaining, total,
                    "Memverifikasi file game");
        } catch (Exception e) {
            if (e instanceof PatchException) throw e;
            throw new PatchException("rollback belum selesai: " + e.getMessage()
                    + " Tutup dan buka lagi aplikasi untuk menyelesaikannya.", e);
        }
        writeJournal(enJournal(m));
        report(progress, total, total, "English aktif");
    }

    // ------------------------------------------------------------------
    // Eksekusi ops
    // ------------------------------------------------------------------

    private List<Unit> allUnits(Manifest m) {
        List<Unit> units = new ArrayList<>();
        for (int i = 0; i < m.xorOps.size(); i++) {
            Op op = m.xorOps.get(i);
            for (long off = 0; off < op.length; off += UNIT_MAX) {
                long len = Math.min(UNIT_MAX, op.length - off);
                units.add(new Unit(i, op.offset + off, len, op.blobOffset + off));
            }
        }
        return units;
    }

    private List<Unit> journalUnits(Manifest m, Journal j) {
        if ("list".equals(j.queueMode) && j.queue != null) return j.queue;
        List<Unit> units = allUnits(m);
        if ("all-reverse".equals(j.queueMode)) Collections.reverse(units);
        return units;
    }

    /* XOR units[start..] per batch. Sebelum batch ditulis, jurnal mencatat
     * hash region sebelum/sesudah; sesudah batch, file di-sync. Bila
     * resumeBatch, batch jurnal pertama dicek hash-nya: unit yang sudah
     * berubah dilewati, yang belum di-XOR. */
    private void executeXor(Manifest m, List<Unit> units, Journal j, long start,
                            boolean resumeBatch, Progress progress,
                            long progressBase, long progressTotal, String stage) throws Exception {
        long pos = start;
        long doneBytes = 0;
        for (long i = 0; i < start && i < units.size(); i++) doneBytes += units.get((int) i).length;
        if (resumeBatch && j.batchStart == pos && j.batchBefore != null && j.batchAfter != null) {
            long end = Math.min(j.batchEnd, units.size());
            for (long i = pos; i < end; i++) {
                int k = (int) (i - pos);
                Unit u = units.get((int) i);
                if (k < j.batchBefore.size() && k < j.batchAfter.size()) {
                    String now = regionHash(m, u);
                    if (now.equals(j.batchAfter.get(k))) { doneBytes += u.length; continue; }
                    if (!now.equals(j.batchBefore.get(k)))
                        throw new PatchException("file game berubah sebagian di tengah rollback ("
                                + m.xorOps.get(u.opIndex).file
                                + "); import ulang PKG untuk memulihkan");
                }
                xorUnit(m, u);
                doneBytes += u.length;
            }
            syncRafs();
            pos = end;
            j.xorDone = pos; j.batchStart = j.batchEnd = -1;
            j.batchBefore = j.batchAfter = null;
            writeJournal(j);
            report(progress, progressBase + doneBytes, progressTotal, stage);
        }
        while (pos < units.size()) {
            long batchEnd = pos;
            long batchBytes = 0;
            while (batchEnd < units.size()
                    && (batchEnd == pos
                        || (batchBytes + units.get((int) batchEnd).length <= BATCH_MAX_BYTES
                            && batchEnd - pos < BATCH_MAX_UNITS
                            && !m.xorOverlap))) {
                batchBytes += units.get((int) batchEnd).length;
                batchEnd++;
            }
            List<byte[]> after = new ArrayList<>();
            List<String> beforeHashes = new ArrayList<>();
            List<String> afterHashes = new ArrayList<>();
            for (long i = pos; i < batchEnd; i++) {
                Unit u = units.get((int) i);
                byte[] region = readRegion(m, u);
                beforeHashes.add(sha256Hex(region));
                byte[] blob = readBlob(u.blobOffset, (int) u.length);
                for (int k = 0; k < region.length; k++) region[k] ^= blob[k];
                afterHashes.add(sha256Hex(region));
                after.add(region);
            }
            j.xorDone = pos;
            j.batchStart = pos; j.batchEnd = batchEnd;
            j.batchBefore = beforeHashes; j.batchAfter = afterHashes;
            writeJournal(j);
            for (long i = pos; i < batchEnd; i++) {
                Unit u = units.get((int) i);
                writeRegion(m, u, after.get((int) (i - pos)));
            }
            syncRafs();
            doneBytes += batchBytes;
            pos = batchEnd;
            report(progress, progressBase + doneBytes, progressTotal, stage);
        }
        j.xorDone = pos;
        j.batchStart = j.batchEnd = -1;
        j.batchBefore = j.batchAfter = null;
        writeJournal(j);
    }

    private void xorUnit(Manifest m, Unit u) throws Exception {
        byte[] region = readRegion(m, u);
        byte[] blob = readBlob(u.blobOffset, (int) u.length);
        for (int k = 0; k < region.length; k++) region[k] ^= blob[k];
        writeRegion(m, u, region);
    }

    private void executeAppend(Manifest m, Progress progress, long base, long total) throws Exception {
        Map<String, Long> cursor = new HashMap<>();
        long done = 0;
        for (Op op : m.appendOps) {
            TargetFile tf = m.byPath.get(op.file);
            long at = cursor.getOrDefault(op.file, tf.sizeOriginal);
            RandomAccessFile raf = raf(m, op.file);
            long remaining = op.length;
            long blobAt = op.blobOffset;
            raf.seek(at);
            while (remaining > 0) {
                int chunk = (int) Math.min(1 << 20, remaining);
                raf.write(readBlob(blobAt, chunk));
                blobAt += chunk;
                remaining -= chunk;
            }
            cursor.put(op.file, at + op.length);
            done += op.length;
            report(progress, base + done, total, "Menerapkan patch Bahasa Indonesia");
        }
        for (Map.Entry<String, Long> e : cursor.entrySet()) {
            RandomAccessFile raf = raf(m, e.getKey());
            raf.setLength(m.byPath.get(e.getKey()).sizeApplied);
        }
        syncRafs();
    }

    private void executeSet(Manifest m, Progress progress, long base, long total) throws Exception {
        long done = 0;
        for (Op op : m.setOps) {
            writeBlobTo(m, op);
            done += op.length;
            report(progress, base + done, total, "Menerapkan patch Bahasa Indonesia");
        }
        syncRafs();
    }

    private void executeSetOriginal(Manifest m, Progress progress, long base, long total) throws Exception {
        long done = 0;
        // Kebalikan urutan apply (bin dikembalikan lebih dulu tidak masalah:
        // region set disjoint dari xor/append menurut konstruksi paket).
        for (int i = m.setOps.size() - 1; i >= 0; i--) {
            Op op = m.setOps.get(i);
            byte[] original = Base64.getDecoder().decode(op.originalB64);
            if (original.length != op.length)
                throw new PatchException("original_b64 tidak sama length op set: " + op.file);
            RandomAccessFile raf = raf(m, op.file);
            raf.seek(op.offset);
            raf.write(original);
            done += op.length;
            report(progress, base + done, total, "Mengembalikan bahasa Inggris");
        }
        syncRafs();
    }

    private void executeTruncate(Manifest m) throws Exception {
        for (TargetFile tf : m.files) {
            if (tf.sizeApplied == tf.sizeOriginal) continue;
            RandomAccessFile raf = raf(m, tf.path);
            if (raf.length() != tf.sizeOriginal) raf.setLength(tf.sizeOriginal);
        }
        syncRafs();
    }

    private void writeBlobTo(Manifest m, Op op) throws Exception {
        RandomAccessFile raf = raf(m, op.file);
        raf.seek(op.offset);
        long remaining = op.length;
        long blobAt = op.blobOffset;
        while (remaining > 0) {
            int chunk = (int) Math.min(1 << 20, remaining);
            raf.write(readBlob(blobAt, chunk));
            blobAt += chunk;
            remaining -= chunk;
        }
    }

    private void prevalidateSetOriginals(Manifest m) throws PatchException {
        for (Op op : m.setOps) {
            byte[] original;
            try {
                original = Base64.getDecoder().decode(op.originalB64);
            } catch (IllegalArgumentException e) {
                throw new PatchException("original_b64 tidak valid: " + op.file + " @" + op.offset, e);
            }
            if (original.length != op.length)
                throw new PatchException("original_b64 tidak sama length op set: " + op.file);
        }
    }

    // ------------------------------------------------------------------
    // Verifikasi SHA-256 streaming
    // ------------------------------------------------------------------

    private void verify(Manifest m, boolean applied, Progress progress,
                        long base, long total, String stage) throws Exception {
        List<String> bad = new ArrayList<>();
        long done = 0;
        for (TargetFile tf : m.files) {
            long wantSize = applied ? tf.sizeApplied : tf.sizeOriginal;
            String wantSha = applied ? tf.shaApplied : tf.shaOriginal;
            File f = targetFile(tf);
            if (!f.isFile() || f.length() != wantSize) {
                bad.add(tf.path + " (ukuran " + (f.isFile() ? f.length() : -1)
                        + ", harusnya " + wantSize + ")");
                done += wantSize;
                continue;
            }
            String sha = sha256File(f, progress, base + done, total, stage);
            if (!sha.equals(wantSha)) bad.add(tf.path + " (sha256 tidak cocok)");
            done += wantSize;
            report(progress, base + done, total, stage);
        }
        if (!bad.isEmpty())
            throw new PatchException("verifikasi " + (applied ? "patch" : "file asli")
                    + " gagal: " + String.join(", ", bad));
    }

    private boolean hashesMatch(Manifest m, boolean applied, Progress progress) {
        try {
            long total = Math.max(1, sumSizes(m, applied));
            verify(m, applied, progress, 0, total, "Memeriksa file game");
            return true;
        } catch (Exception e) {
            return false;
        }
    }

    private static String sha256File(File f, Progress progress, long base, long total,
                                     String stage) throws Exception {
        MessageDigest md = MessageDigest.getInstance("SHA-256");
        byte[] buf = new byte[1 << 20];
        long done = 0, lastReport = 0;
        try (InputStream in = new FileInputStream(f)) {
            for (int k; (k = in.read(buf)) > 0; ) {
                md.update(buf, 0, k);
                done += k;
                if (done - lastReport >= (8L << 20)) {
                    lastReport = done;
                    report(progress, base + done, total, stage);
                }
            }
        }
        return hex(md.digest());
    }

    private static long sumSizes(Manifest m, boolean applied) {
        long sum = 0;
        for (TargetFile tf : m.files) sum += applied ? tf.sizeApplied : tf.sizeOriginal;
        return sum;
    }

    // ------------------------------------------------------------------
    // Delta blob
    // ------------------------------------------------------------------

    private void prepareDelta(Manifest m) throws Exception {
        if (deltaRaf != null) return;
        stateDir.mkdirs();
        File tmp = new File(stateDir, "delta.bin.tmp");
        File bin = new File(stateDir, "delta.bin");
        long written = 0;
        try (InputStream raw = deltaSource.open();
             GZIPInputStream gz = new GZIPInputStream(raw);
             FileOutputStream out = new FileOutputStream(tmp)) {
            if (raw == null) throw new PatchException("delta patch tidak ditemukan di APK");
            byte[] buf = new byte[1 << 20];
            for (int k; (k = gz.read(buf)) > 0; ) {
                out.write(buf, 0, k);
                written += k;
            }
            out.getFD().sync();
        } catch (PatchException e) {
            tmp.delete();
            throw e;
        } catch (Exception e) {
            tmp.delete();
            throw new PatchException("delta patch tidak bisa dibuka/didekompresi: " + e.getMessage(), e);
        }
        moveReplace(tmp, bin);
        deltaLength = written;
        for (Op op : m.xorOps) checkBlobRange(op);
        for (Op op : m.appendOps) checkBlobRange(op);
        for (Op op : m.setOps) checkBlobRange(op);
        deltaRaf = new RandomAccessFile(bin, "r");
    }

    private void checkBlobRange(Op op) throws PatchException {
        if (op.blobOffset + op.length > deltaLength)
            throw new PatchException("op " + op.type + " " + op.file
                    + " menunjuk di luar delta patch (" + op.blobOffset + "+" + op.length
                    + " > " + deltaLength + ")");
    }

    private byte[] readBlob(long offset, int length) throws IOException {
        byte[] buf = new byte[length];
        synchronized (this) {
            deltaRaf.seek(offset);
            deltaRaf.readFully(buf);
        }
        return buf;
    }

    private void cleanupDelta() {
        try { if (deltaRaf != null) deltaRaf.close(); } catch (Exception ignored) { }
        deltaRaf = null;
        deltaLength = -1;
        new File(stateDir, "delta.bin").delete();
        new File(stateDir, "delta.bin.tmp").delete();
    }

    private void checkFreeSpace(long need) throws PatchException {
        try {
            long free = fsDir.getUsableSpace();
            if (free > 0 && free < need)
                throw new PatchException("ruang kosong tidak cukup untuk patch (butuh sekitar "
                        + (need >> 20) + " MB, tersedia " + (free >> 20) + " MB)");
        } catch (PatchException e) {
            throw e;
        } catch (Exception ignored) { }
    }

    // ------------------------------------------------------------------
    // Akses file target
    // ------------------------------------------------------------------

    private RandomAccessFile raf(Manifest m, String path) throws Exception {
        RandomAccessFile raf = rafCache.get(path);
        if (raf == null) {
            File f = targetFile(m.byPath.get(path));
            if (!f.isFile()) throw new PatchException("file game tidak ditemukan: " + path);
            raf = new RandomAccessFile(f, "rw");
            rafCache.put(path, raf);
        }
        return raf;
    }

    private byte[] readRegion(Manifest m, Unit u) throws Exception {
        byte[] buf = new byte[(int) u.length];
        RandomAccessFile raf = raf(m, m.xorOps.get(u.opIndex).file);
        raf.seek(u.offset);
        raf.readFully(buf);
        return buf;
    }

    private void writeRegion(Manifest m, Unit u, byte[] bytes) throws Exception {
        RandomAccessFile raf = raf(m, m.xorOps.get(u.opIndex).file);
        raf.seek(u.offset);
        raf.write(bytes);
    }

    private String regionHash(Manifest m, Unit u) throws Exception {
        return sha256Hex(readRegion(m, u));
    }

    private void syncRafs() throws IOException {
        for (RandomAccessFile raf : rafCache.values()) raf.getFD().sync();
    }

    private void closeRafs() {
        for (RandomAccessFile raf : rafCache.values()) {
            try { raf.close(); } catch (Exception ignored) { }
        }
        rafCache.clear();
    }

    // ------------------------------------------------------------------
    // Jurnal state.json
    // ------------------------------------------------------------------

    private Journal appliedJournal(Manifest m) {
        Journal j = new Journal();
        j.phase = "applied"; j.patchId = m.patchId; j.patchVersion = m.patchVersion;
        j.xorDone = allUnits(m).size();
        return j;
    }

    private Journal enJournal(Manifest m) {
        Journal j = new Journal();
        j.phase = "en"; j.patchId = m.patchId; j.patchVersion = m.patchVersion;
        j.xorDone = 0;
        return j;
    }

    private String journalPhase() {
        try {
            Journal j = readJournal();
            return j != null ? j.phase : "";
        } catch (Exception e) {
            return "";
        }
    }

    private Journal readJournal() throws Exception {
        File f = new File(stateDir, "state.json");
        if (!f.isFile()) return null;
        Map<String, Object> o;
        try (InputStream in = new FileInputStream(f)) {
            o = asObject(Json.parse(new String(readAll(in, 64L << 20), StandardCharsets.UTF_8)), "state");
        }
        Journal j = new Journal();
        j.phase = asString(o.get("phase"), "en");
        j.patchId = asString(o.get("patch_id"), "");
        j.patchVersion = asString(o.get("patch_version"), "");
        j.queueMode = asString(o.get("xor_queue_mode"), "all");
        j.xorDone = asLong(o.get("xor_done"), 0);
        j.batchStart = asLong(o.get("batch_start"), -1);
        j.batchEnd = asLong(o.get("batch_end"), -1);
        j.note = asString(o.get("note"), "");
        if (o.get("xor_queue") instanceof List) {
            j.queue = new ArrayList<>();
            for (Object e : asArray(o.get("xor_queue"), "xor_queue")) {
                List<Object> a = asArray(e, "xor_queue[]");
                if (a.size() == 4)
                    j.queue.add(new Unit((int) asLong(a.get(0), 0), asLong(a.get(1), 0),
                            asLong(a.get(2), 0), asLong(a.get(3), 0)));
            }
        }
        j.batchBefore = asStringList(o.get("batch_before"));
        j.batchAfter = asStringList(o.get("batch_after"));
        return j;
    }

    private void writeJournal(Journal j) throws IOException {
        stateDir.mkdirs();
        StringBuilder s = new StringBuilder();
        s.append("{\n");
        field(s, "schema", "1", true);
        field(s, "phase", Json.quote(j.phase), true);
        field(s, "patch_id", Json.quote(j.patchId), true);
        field(s, "patch_version", Json.quote(j.patchVersion), true);
        field(s, "updated_at_ms", String.valueOf(System.currentTimeMillis()), true);
        field(s, "xor_queue_mode", Json.quote(j.queueMode), true);
        if ("list".equals(j.queueMode) && j.queue != null) {
            StringBuilder q = new StringBuilder("[");
            for (int i = 0; i < j.queue.size(); i++) {
                Unit u = j.queue.get(i);
                if (i > 0) q.append(',');
                q.append('[').append(u.opIndex).append(',').append(u.offset)
                        .append(',').append(u.length).append(',').append(u.blobOffset).append(']');
            }
            field(s, "xor_queue", q.append(']').toString(), true);
        }
        field(s, "xor_done", String.valueOf(j.xorDone), true);
        field(s, "batch_start", String.valueOf(j.batchStart), true);
        field(s, "batch_end", String.valueOf(j.batchEnd), true);
        if (j.batchBefore != null) field(s, "batch_before", Json.stringArray(j.batchBefore), true);
        if (j.batchAfter != null) field(s, "batch_after", Json.stringArray(j.batchAfter), true);
        field(s, "note", Json.quote(j.note), false);
        s.append("}\n");
        File tmp = new File(stateDir, "state.json.tmp");
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            out.write(s.toString().getBytes(StandardCharsets.UTF_8));
            out.getFD().sync();
        }
        moveReplace(tmp, new File(stateDir, "state.json"));
        syncDir(stateDir);
    }

    private static void field(StringBuilder s, String name, String value, boolean comma) {
        s.append(" \"").append(name).append("\": ").append(value).append(comma ? ",\n" : "\n");
    }

    private static void moveReplace(File from, File to) throws IOException {
        try {
            Files.move(from.toPath(), to.toPath(),
                    StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
        } catch (Exception e) {
            Files.move(from.toPath(), to.toPath(), StandardCopyOption.REPLACE_EXISTING);
        }
    }

    private static void syncDir(File dir) {
        try (RandomAccessFile raf = new RandomAccessFile(dir, "r")) {
            raf.getFD().sync();
        } catch (Exception ignored) { }
    }

    // ------------------------------------------------------------------
    // Util
    // ------------------------------------------------------------------

    private static void report(Progress p, long done, long total, String stage) {
        if (p != null) p.onProgress(Math.min(done, total), Math.max(1, total), stage);
    }

    private static byte[] readAll(InputStream in, long max) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[1 << 16];
        for (int k; (k = in.read(buf)) > 0; ) {
            out.write(buf, 0, k);
            if (out.size() > max) throw new IOException("file terlalu besar");
        }
        return out.toByteArray();
    }

    private static String sha256Hex(byte[] bytes) throws Exception {
        return hex(MessageDigest.getInstance("SHA-256").digest(bytes));
    }

    private static String hex(byte[] bytes) {
        StringBuilder s = new StringBuilder(bytes.length * 2);
        for (byte b : bytes) s.append(Character.forDigit((b >> 4) & 0xf, 16))
                .append(Character.forDigit(b & 0xf, 16));
        return s.toString();
    }

    private static boolean isSha256(String s) {
        if (s == null || s.length() != 64) return false;
        for (int i = 0; i < s.length(); i++)
            if (Character.digit(s.charAt(i), 16) < 0) return false;
        return true;
    }

    @SuppressWarnings("unchecked")
    private static Map<String, Object> asObject(Object o, String what) throws PatchException {
        if (!(o instanceof Map)) throw new PatchException(what + " bukan objek JSON");
        return (Map<String, Object>) o;
    }

    @SuppressWarnings("unchecked")
    private static List<Object> asArray(Object o, String what) throws PatchException {
        if (!(o instanceof List)) throw new PatchException(what + " bukan array JSON");
        return (List<Object>) o;
    }

    private static String asString(Object o, String fallback) {
        return o instanceof String ? (String) o : fallback;
    }

    private static long asLong(Object o, long fallback) {
        return o instanceof Number ? ((Number) o).longValue() : fallback;
    }

    private static List<String> asStringList(Object o) {
        if (!(o instanceof List)) return null;
        List<String> out = new ArrayList<>();
        for (Object e : (List<?>) o) out.add(String.valueOf(e));
        return out;
    }

    /* Parser JSON minimal (objek/array/string/angka/bool/null) supaya kelas
     * ini tidak bergantung org.json Android dan bisa diuji di JVM. */
    private static final class Json {
        private final String s;
        private int i;

        private Json(String s) { this.s = s; }

        static Object parse(String s) throws PatchException {
            Json j = new Json(s);
            Object v = j.value();
            j.ws();
            if (j.i != j.s.length()) throw new PatchException("JSON tidak valid di posisi " + j.i);
            return v;
        }

        private void ws() {
            while (i < s.length() && " \t\r\n".indexOf(s.charAt(i)) >= 0) i++;
        }

        private Object value() throws PatchException {
            ws();
            if (i >= s.length()) throw new PatchException("JSON terpotong");
            char c = s.charAt(i);
            if (c == '{') return object();
            if (c == '[') return array();
            if (c == '"') return string();
            if (c == 't') { expect("true"); return Boolean.TRUE; }
            if (c == 'f') { expect("false"); return Boolean.FALSE; }
            if (c == 'n') { expect("null"); return null; }
            return number();
        }

        private void expect(String word) throws PatchException {
            if (!s.startsWith(word, i)) throw new PatchException("JSON tidak valid di posisi " + i);
            i += word.length();
        }

        private Map<String, Object> object() throws PatchException {
            Map<String, Object> map = new LinkedHashMap<>();
            i++;
            ws();
            if (i < s.length() && s.charAt(i) == '}') { i++; return map; }
            while (true) {
                ws();
                String key = string();
                ws();
                if (i >= s.length() || s.charAt(i) != ':')
                    throw new PatchException("JSON: ':' hilang di posisi " + i);
                i++;
                map.put(key, value());
                ws();
                if (i < s.length() && s.charAt(i) == ',') { i++; continue; }
                if (i < s.length() && s.charAt(i) == '}') { i++; return map; }
                throw new PatchException("JSON: '}' hilang di posisi " + i);
            }
        }

        private List<Object> array() throws PatchException {
            List<Object> list = new ArrayList<>();
            i++;
            ws();
            if (i < s.length() && s.charAt(i) == ']') { i++; return list; }
            while (true) {
                list.add(value());
                ws();
                if (i < s.length() && s.charAt(i) == ',') { i++; continue; }
                if (i < s.length() && s.charAt(i) == ']') { i++; return list; }
                throw new PatchException("JSON: ']' hilang di posisi " + i);
            }
        }

        private String string() throws PatchException {
            if (i >= s.length() || s.charAt(i) != '"')
                throw new PatchException("JSON: string diharapkan di posisi " + i);
            i++;
            StringBuilder out = new StringBuilder();
            while (i < s.length()) {
                char c = s.charAt(i++);
                if (c == '"') return out.toString();
                if (c == '\\') {
                    if (i >= s.length()) break;
                    char e = s.charAt(i++);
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
                            if (i + 4 > s.length()) throw new PatchException("JSON: \\u terpotong");
                            out.append((char) Integer.parseInt(s.substring(i, i + 4), 16));
                            i += 4;
                            break;
                        default: throw new PatchException("JSON: escape tidak dikenal \\" + e);
                    }
                } else {
                    out.append(c);
                }
            }
            throw new PatchException("JSON: string tidak ditutup");
        }

        private Number number() throws PatchException {
            int start = i;
            while (i < s.length() && "-+0123456789.eE".indexOf(s.charAt(i)) >= 0) i++;
            if (start == i) throw new PatchException("JSON: nilai tidak dikenal di posisi " + i);
            String text = s.substring(start, i);
            try {
                return Long.parseLong(text);
            } catch (NumberFormatException e) {
                try {
                    return Double.parseDouble(text);
                } catch (NumberFormatException e2) {
                    throw new PatchException("JSON: angka tidak valid " + text);
                }
            }
        }

        static String quote(String s) {
            StringBuilder out = new StringBuilder("\"");
            for (int k = 0; k < s.length(); k++) {
                char c = s.charAt(k);
                if (c == '"' || c == '\\') out.append('\\').append(c);
                else if (c < 0x20) out.append(String.format("\\u%04x", (int) c));
                else out.append(c);
            }
            return out.append('"').toString();
        }

        static String stringArray(List<String> list) {
            StringBuilder out = new StringBuilder("[");
            for (int k = 0; k < list.size(); k++) {
                if (k > 0) out.append(',');
                out.append(quote(list.get(k)));
            }
            return out.append(']').toString();
        }
    }
}
