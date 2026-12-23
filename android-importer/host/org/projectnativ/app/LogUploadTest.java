/* Host test LogUpload + DiagnosticsExport: fulllog masuk bundle
 * Kirim log dengan sanitasi sama seperti session.log, ekor fulllog
 * terbaru diprioritaskan, dan rencana potong menjamin fulllog tidak
 * membuat bundle ditolak endpoint (zip <= 5 MiB, isi <= 24 MiB).
 * Kelas yang dites mengimpor Android, jadi kompilasi + jalan perlu
 * android.jar di classpath (method Android tidak pernah dipanggil:
 * yang dites murni file/rencana/sanitasi).
 *   javac --release 11 -cp toolchain-android/sdk/platforms/android-36/android.jar \
 *     -d /tmp/logupload-test \
 *     android-importer/src/org/projectnativ/app/LogUpload.java \
 *     android-importer/src/org/projectnativ/app/DiagnosticsExport.java \
 *     android-importer/host/org/projectnativ/app/LogUploadTest.java
 *   java -cp /tmp/logupload-test:toolchain-android/sdk/platforms/android-36/android.jar \
 *     org.projectnativ.app.LogUploadTest */
package org.projectnativ.app;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

public final class LogUploadTest {
    static int checks, failed;
    static void check(boolean c, String what) {
        checks++;
        if (!c) { failed++; System.out.println("FAIL " + what); }
    }

    static String zipEntryText(byte[] zipBytes, String wanted) throws Exception {
        try (ZipInputStream in = new ZipInputStream(new ByteArrayInputStream(zipBytes))) {
            for (ZipEntry e; (e = in.getNextEntry()) != null; ) {
                byte[] data = in.readAllBytes();
                if (wanted.equals(e.getName()))
                    return new String(data, StandardCharsets.UTF_8);
            }
        }
        return null;
    }

    static boolean zipHasEntry(byte[] zipBytes, String wanted) throws Exception {
        return zipEntryText(zipBytes, wanted) != null;
    }

    public static void main(String[] args) throws Exception {
        File dir = Files.createTempDirectory("logupload-test").toFile();
        String dataPath = dir.getAbsolutePath();
        String internalPath = "/data/data/org.projectnativ.app";

        /* --- sanitasi: sama untuk session.log dan fulllog --- */
        check(("buka ~/fulllog.log dari ~").equals(LogUpload.sanitizeLogLine(
                "buka " + dataPath + "/fulllog.log dari " + internalPath,
                dataPath, internalPath)), "path absolut -> ~");
        check("open_psid = <removed>".equals(LogUpload.sanitizeLogLine(
                "open_psid = abc123", dataPath, internalPath)), "open_psid dibuang");
        check("  np_online_id=<removed>".equals(LogUpload.sanitizeLogLine(
                "  np_online_id=rahasia", dataPath, internalPath)), "np_* dibuang");
        check("baris biasa 123".equals(LogUpload.sanitizeLogLine(
                "baris biasa 123", dataPath, internalPath)), "baris biasa utuh");
        check("online_id = <removed>".equals(DiagnosticsExport.sanitizeLogLine(
                "online_id = siapa", dataPath, internalPath)),
                "DiagnosticsExport sanitasi sama");

        /* --- writeSanitizedLog: ekor + penanda + sanitasi --- */
        File full = new File(dir, "fulllog.log");
        StringBuilder sb = new StringBuilder();
        sb.append("AWAL-SEKALI\n");
        for (int i = 0; i < 200; i++) sb.append("baris pengisi ").append(i).append('\n');
        sb.append("open_psid = janganbocor\n");
        sb.append("path ").append(dataPath).append("/x\n");
        sb.append("EKOR-TERAKHIR\n");
        Files.write(full.toPath(), sb.toString().getBytes(StandardCharsets.UTF_8));

        ByteArrayOutputStream bos = new ByteArrayOutputStream();
        long written;
        try (ZipOutputStream zip = new ZipOutputStream(bos)) {
            written = LogUpload.writeSanitizedLog(zip, full, "fulllog.log",
                    dataPath, internalPath, 200);
        }
        String tail = zipEntryText(bos.toByteArray(), "fulllog.log");
        check(tail != null, "entry fulllog.log ada");
        check(tail != null && tail.startsWith("[fulllog.log dipotong: diambil dari 200"
                + " byte terakhir dari " + full.length() + " byte"),
                "penanda potong jelas + ukuran asli");
        check(tail != null && tail.contains("EKOR-TERAKHIR"), "ekor terbaru disertakan");
        check(tail != null && !tail.contains("AWAL-SEKALI"), "awal tidak disertakan");
        check(tail != null && !tail.contains("janganbocor")
                && tail.contains("open_psid = <removed>"), "identitas di ekor dibuang");
        check(tail != null && !tail.contains(dataPath) && tail.contains("path ~/x"),
                "path di ekor -> ~");
        check(written == tail.getBytes(StandardCharsets.UTF_8).length,
                "byte tertulis terhitung benar");

        /* Tanpa potong: tidak ada penanda. */
        bos.reset();
        try (ZipOutputStream zip = new ZipOutputStream(bos)) {
            LogUpload.writeSanitizedLog(zip, full, "fulllog.log",
                    dataPath, internalPath, full.length());
        }
        String whole = zipEntryText(bos.toByteArray(), "fulllog.log");
        check(whole != null && whole.startsWith("AWAL-SEKALI")
                && !whole.contains("dipotong"), "muat penuh: tanpa penanda");

        /* tail 0: penanda saja, isi tidak bocor. */
        bos.reset();
        try (ZipOutputStream zip = new ZipOutputStream(bos)) {
            LogUpload.writeSanitizedLog(zip, full, "fulllog.log",
                    dataPath, internalPath, 0);
        }
        String markerOnly = zipEntryText(bos.toByteArray(), "fulllog.log");
        check(markerOnly != null && markerOnly.contains("tidak disertakan di bundle")
                && markerOnly.contains(String.valueOf(full.length()))
                && !markerOnly.contains("EKOR-TERAKHIR"),
                "tail 0: penanda tidak-disertakan saja");

        /* --- metadata fulllog --- */
        File fullPrev = new File(dir, "fulllog.prev.log");
        Files.write(fullPrev.toPath(), "prev\n".getBytes(StandardCharsets.UTF_8));
        Map<String, Object> meta = LogUpload.fulllogMetadata(full, 200, fullPrev, 5);
        check(Boolean.TRUE.equals(meta.get("fulllogPresent")), "meta fulllogPresent");
        check(Long.valueOf(full.length()).equals(meta.get("fulllogBytes")),
                "meta fulllogBytes ukuran asli");
        check(Long.valueOf(200).equals(meta.get("fulllogIncludedTailBytes")),
                "meta fulllogIncludedTailBytes");
        check(Boolean.TRUE.equals(meta.get("fulllogTruncated")), "meta fulllogTruncated");
        check(Boolean.TRUE.equals(meta.get("fulllogPrevPresent"))
                && Boolean.FALSE.equals(meta.get("fulllogPrevTruncated")),
                "meta fulllogPrev utuh tidak truncated");
        Map<String, Object> metaNone = LogUpload.fulllogMetadata(
                new File(dir, "tidak-ada.log"), 0, new File(dir, "tidak-ada2.log"), 0);
        check(Boolean.FALSE.equals(metaNone.get("fulllogPresent"))
                && Long.valueOf(0).equals(metaNone.get("fulllogBytes"))
                && Boolean.FALSE.equals(metaNone.get("fulllogPrevPresent")),
                "meta fulllog tidak ada");

        /* --- rencana awal: ekor fulllog terbaru paling besar --- */
        LogUpload.BundlePlan plan = new LogUpload.BundlePlan(
                99_000_000, 99_000_000, 99_000_000, 99_000_000, 1_900_000);
        check(plan.tail[LogUpload.BundlePlan.SESSION] == 3_000_000, "awal session 3 MB");
        check(plan.tail[LogUpload.BundlePlan.SESSION_PREV] == 3_000_000,
                "awal session.prev 3 MB");
        check(plan.tail[LogUpload.BundlePlan.FULLLOG] == 12_000_000,
                "awal fulllog 12 MB (prioritas)");
        check(plan.tail[LogUpload.BundlePlan.FULLLOG_PREV] == 3_000_000,
                "awal fulllog.prev 3 MB");
        check(plan.recipes, "awal recipes ikut");
        LogUpload.BundlePlan small = new LogUpload.BundlePlan(10, 20, 30, 40, 0);
        check(small.tail[LogUpload.BundlePlan.FULLLOG] == 30
                && small.totalTailBytes() == 100 && !small.recipes,
                "file kecil: ekor = ukuran file");

        /* --- shrink: fulllog.prev dulu, fulllog terbaru terakhir --- */
        LogUpload.BundlePlan p1 = new LogUpload.BundlePlan(
                99_000_000, 99_000_000, 99_000_000, 99_000_000, 1_900_000);
        check(p1.shrink(1_000_000), "shrink 1 MB berubah");
        check(p1.tail[LogUpload.BundlePlan.FULLLOG_PREV] == 2_000_000
                && p1.tail[LogUpload.BundlePlan.FULLLOG] == 12_000_000
                && p1.tail[LogUpload.BundlePlan.SESSION_PREV] == 3_000_000,
                "potong pertama hanya fulllog.prev");

        LogUpload.BundlePlan p2 = new LogUpload.BundlePlan(
                99_000_000, 99_000_000, 99_000_000, 99_000_000, 1_900_000);
        p2.shrink(6_000_000);
        check(p2.tail[LogUpload.BundlePlan.FULLLOG_PREV] == 0
                && p2.tail[LogUpload.BundlePlan.SESSION_PREV] == 128_000
                && p2.recipes
                && p2.tail[LogUpload.BundlePlan.FULLLOG] == 12_000_000,
                "kelebihan sedang: prev dipotong, recipes+fulllog utuh");

        LogUpload.BundlePlan p3 = new LogUpload.BundlePlan(
                99_000_000, 99_000_000, 99_000_000, 99_000_000, 1_900_000);
        p3.shrink(10_000_000);
        check(p3.tail[LogUpload.BundlePlan.FULLLOG_PREV] == 0
                && !p3.recipes
                && p3.tail[LogUpload.BundlePlan.SESSION] == 1_000_000
                && p3.tail[LogUpload.BundlePlan.FULLLOG] > 11_000_000,
                "kelebihan besar: recipes+session dipotong sebelum fulllog");

        LogUpload.BundlePlan p4 = new LogUpload.BundlePlan(
                99_000_000, 99_000_000, 99_000_000, 99_000_000, 1_900_000);
        check(p4.shrink(100_000_000), "shrink raksasa berubah");
        check(p4.totalTailBytes() == 0 && !p4.recipes,
                "paling buruk semua log penanda saja");
        check(!p4.shrink(1_000_000), "sudah habis: shrink false (loop berhenti)");
        check(!p4.shrink(0), "shrink 0 false");

        /* --- taksiran potong dari hasil zip sungguhan --- */
        long cut = LogUpload.rawCutNeeded(6L << 20, 12L << 20);
        check(cut > 2_400_000 && cut < 3_000_000,
                "zip 6 MiB isi 12 MiB: potong ~2,5 MB mentah (dapat " + cut + ")");
        long cutUnzipped = LogUpload.rawCutNeeded(4L << 20, 30L << 20);
        check(cutUnzipped >= (30L << 20) - (24L << 20),
                "isi >24 MiB: potong sekurang-kurangnya kelebihannya");

        /* --- simulasi loop buildBundle: tulis -> ukur -> potong ---
         * Perf+metadata 504 KB tidak dipotong. Dua skenario kompresi:
         * teks log biasa (~4:1) fulllog utuh; terburuk tidak bisa
         * dikompresi (1:1) bundle tetap muat dan ekor fulllog
         * terbaru masih tersisa besar. */
        for (double ratio : new double[] {4.0, 1.0}) {
            LogUpload.BundlePlan sim = new LogUpload.BundlePlan(
                    99_000_000, 99_000_000, 99_000_000, 99_000_000, 1_900_000);
            long other = 504_000;
            int attempts = 0;
            long zipBytes;
            do {
                long unzipped = sim.totalTailBytes()
                        + (sim.recipes ? sim.recipesBytes : 0) + other;
                zipBytes = (long) (unzipped / ratio);
                attempts++;
                if (zipBytes <= (5L << 20)) break;
            } while (attempts < 8 && sim.shrink(LogUpload.rawCutNeeded(zipBytes,
                    sim.totalTailBytes() + (sim.recipes ? sim.recipesBytes : 0) + other)));
            check(zipBytes <= (5L << 20) && attempts <= 8,
                    "simulasi rasio " + ratio + ": bundle muat 5 MiB dalam "
                            + attempts + " percobaan");
            if (ratio == 4.0)
                check(sim.tail[LogUpload.BundlePlan.FULLLOG] == 12_000_000,
                        "rasio 4:1 fulllog 12 MB utuh, yang dipotong fulllog.prev");
            else
                check(sim.tail[LogUpload.BundlePlan.FULLLOG] >= 1_000_000,
                        "rasio 1:1 ekor fulllog terbaru masih >= 1 MB (dapat "
                                + sim.tail[LogUpload.BundlePlan.FULLLOG] + ")");
        }

        /* --- DiagnosticsExport: fulllog ikut, hasLogs mengenalnya --- */
        File diagDir = Files.createTempDirectory("diag-test").toFile();
        check(!DiagnosticsExport.hasLogs(diagDir), "hasLogs kosong false");
        Files.write(new File(diagDir, "fulllog.log").toPath(),
                ("mulai\nopen_psid = bocor\n" + diagDir.getAbsolutePath() + "/y\n")
                        .getBytes(StandardCharsets.UTF_8));
        Files.write(new File(diagDir, "fulllog.prev.log").toPath(),
                "prev fulllog\n".getBytes(StandardCharsets.UTF_8));
        check(DiagnosticsExport.hasLogs(diagDir), "hasLogs fulllog saja true");
        check(DiagnosticsExport.tailCapFor("fulllog.log") == 16_000_000
                && DiagnosticsExport.tailCapFor("fulllog.prev.log") == 8_000_000
                && DiagnosticsExport.tailCapFor("session.log") == Long.MAX_VALUE,
                "cap ekor DiagnosticsExport");
        ByteArrayOutputStream diagBos = new ByteArrayOutputStream();
        DiagnosticsExport.writeArchive(diagBos, diagDir, new File(internalPath), null);
        byte[] diagZip = diagBos.toByteArray();
        check(zipHasEntry(diagZip, "fulllog.log")
                && zipHasEntry(diagZip, "fulllog.prev.log"),
                "arsip diagnostik berisi fulllog + prev");
        String diagFull = zipEntryText(diagZip, "fulllog.log");
        check(diagFull != null && !diagFull.contains("bocor")
                && !diagFull.contains(diagDir.getAbsolutePath())
                && diagFull.contains("~/y"),
                "fulllog diagnostik tersanitasi");

        System.out.println("LogUploadTest: " + checks + " checks, " + failed + " failed");
        if (failed > 0) System.exit(1);
    }
}
