package org.projectnativ.app;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.ContentResolver;
import android.content.Context;
import android.net.Uri;
import android.os.Build;
import android.provider.DocumentsContract;
import android.util.Log;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.time.Instant;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/* Ekspor diagnostik lokal (Save As / laporan crash): session.log +
 * fulllog.log (log penuh dari native, folder data yang sama) beserta
 * .prev masing-masing, disanitasi sama seperti bundle Kirim log
 * (path absolut -> ~, identitas dibuang). Tidak ada batas endpoint
 * 5 MB di sini, tapi ekor fulllog tetap dibatasi + penanda supaya
 * file hasil tidak raksasa bila sesi sangat panjang.
 * Salinan identik di nativ-SP/runtime/platform/android/ — ubah dua-duanya. */
final class DiagnosticsExport {
    private static final String[] LOGS = {
            "session.log", "session.prev.log", "fulllog.log", "fulllog.prev.log"};
    static final long FULLLOG_TAIL_BYTES = 16_000_000L;
    static final long FULLLOG_PREV_TAIL_BYTES = 8_000_000L;
    private static final Pattern IDENTITY = Pattern.compile("^([ \t]*(?:open_psid|online_id|np_[a-z_]*)[ \t]*=[ \t]*).*$");

    /* Batas ekor per file; session log tidak dibatasi (perilaku lama). */
    static long tailCapFor(String name) {
        if ("fulllog.log".equals(name)) return FULLLOG_TAIL_BYTES;
        if ("fulllog.prev.log".equals(name)) return FULLLOG_PREV_TAIL_BYTES;
        return Long.MAX_VALUE;
    }

    static String sanitizeLogLine(String line, String dataPath, String internalPath) {
        if (dataPath != null && !dataPath.isEmpty()) line = line.replace(dataPath, "~");
        if (internalPath != null && !internalPath.isEmpty())
            line = line.replace(internalPath, "~");
        return IDENTITY.matcher(line).replaceFirst("$1<removed>");
    }

    static boolean hasLogs(File data) {
        for (String name : LOGS) {
            if (new File(data, name).isFile()) return true;
        }
        return false;
    }

    static void save(Context context, File data, Uri destination, boolean crashReport) throws IOException {
        ContentResolver resolver = context.getContentResolver();
        try {
            String report = crashReport ? crashDetails(context) : null;
            File internalData = context.getDataDir();
            OutputStream output = resolver.openOutputStream(destination, "w");
            if (output == null) throw new IOException("No output stream from the file picker");
            writeArchive(output, data, internalData, report);
        } catch (IOException | RuntimeException e) {
            // Save As created this document. Remove it if the provider permits cleanup.
            try {
                DocumentsContract.deleteDocument(resolver, destination);
            } catch (IOException | RuntimeException cleanup) {
                e.addSuppressed(cleanup);
            }
            throw e;
        }
    }

    static void writeArchive(OutputStream output, File data, File internalData, String report) throws IOException {
        try (ZipOutputStream zip = new ZipOutputStream(output)) {
            if (report != null) {
                zip.putNextEntry(new ZipEntry("report.txt"));
                zip.write(report.getBytes(StandardCharsets.UTF_8));
                zip.closeEntry();
            }
            boolean wroteLog = false;
            for (String name : LOGS) {
                File log = new File(data, name);
                if (!log.isFile()) continue;
                writeSanitizedLog(zip, log, name, data.getAbsolutePath(),
                        internalData.getAbsolutePath(), tailCapFor(name));
                wroteLog = true;
            }
            if (!wroteLog && report == null) throw new IOException("No logs found");
        }
    }

    /* Tulis ekor tailBytes terakhir log yang sudah disanitasi;
     * dipotong -> penanda jelas di baris pertama. Sama seperti
     * LogUpload.writeSanitizedLog, tapi file ini harus berdiri
     * sendiri (salinan nativ-SP tidak punya LogUpload). */
    static long writeSanitizedLog(ZipOutputStream zip, File log, String entry,
                                  String dataPath, String internalPath,
                                  long tailBytes) throws IOException {
        ZipEntry e = new ZipEntry(entry);
        e.setTime(log.lastModified());
        zip.putNextEntry(e);
        long written = 0;
        long length = log.length();
        if (tailBytes <= 0 && length > 0) {
            byte[] marker = ("[" + entry + " tidak disertakan: ukuran asli "
                    + length + " byte]\n").getBytes(StandardCharsets.UTF_8);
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
            BufferedReader reader = new BufferedReader(new InputStreamReader(
                    fis, StandardCharsets.UTF_8));
            if (skip > 0) reader.readLine();   // buang baris parsial pertama
            for (String line; (line = reader.readLine()) != null; ) {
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

    private static String crashDetails(Context context) {
        return "Project Nativ Android crash report\n"
                + "Created: " + Instant.now() + "\n"
                + "Package: " + context.getPackageName() + "\n"
                + "Device: " + Build.MANUFACTURER + " " + Build.MODEL + "\n"
                + "Android: " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + ")\n\n"
                + lastAbnormalExit(context);
    }

    private static String lastAbnormalExit(Context context) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return "Android exit history requires Android 11 or newer.\n";
        ActivityManager manager = context.getSystemService(ActivityManager.class);
        if (manager == null) return "Android exit history is unavailable.\n";
        String gameProcess = context.getPackageName() + ":game";
        try {
            for (ApplicationExitInfo exit : manager.getHistoricalProcessExitReasons(context.getPackageName(), 0, 0)) {
                if (!gameProcess.equals(exit.getProcessName())) continue;
                String reason;
                switch (exit.getReason()) {
                    case ApplicationExitInfo.REASON_CRASH: reason = "Java crash"; break;
                    case ApplicationExitInfo.REASON_CRASH_NATIVE: reason = "Native crash"; break;
                    case ApplicationExitInfo.REASON_ANR: reason = "App not responding"; break;
                    case ApplicationExitInfo.REASON_LOW_MEMORY: reason = "Low memory"; break;
                    case ApplicationExitInfo.REASON_SIGNALED: reason = "Terminated by signal"; break;
                    case ApplicationExitInfo.REASON_INITIALIZATION_FAILURE: reason = "Initialization failure"; break;
                    default: continue;
                }
                return "Latest abnormal game process exit\n"
                        + "Time: " + Instant.ofEpochMilli(exit.getTimestamp()) + "\n"
                        + "Reason: " + reason + "\n"
                        + "Status: " + exit.getStatus() + "\n";
            }
        } catch (RuntimeException e) {
            Log.w("Nativ", "Could not read Android exit history", e);
            return "Android exit history is unavailable.\n";
        }
        return "Android has no recorded abnormal exit for the game process.\n";
    }
}
