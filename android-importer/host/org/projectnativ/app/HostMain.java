package org.projectnativ.app;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;

/** Uji host: jalankan logika importer yang sama persis dengan APK. */
public final class HostMain {
    public static void main(String[] args) throws Exception {
        File pkgFile = new File(args[0]);
        File workBinFile = new File(args[1]);
        File outDir = new File(args[2]);
        byte[] workBin;
        try (InputStream in = new FileInputStream(workBinFile)) {
            workBin = in.readAllBytes();
        }
        RandomAccessFile raf = new RandomAccessFile(pkgFile, "r");
        PkgImporter.Source source = new PkgImporter.Source() {
            @Override public long length() throws IOException { return raf.length(); }
            @Override public void readFully(long offset, byte[] buf, int off, int len) throws IOException {
                synchronized (raf) {
                    raf.seek(offset);
                    raf.readFully(buf, off, len);
                }
            }
        };
        long started = System.currentTimeMillis();
        long[] lastPrint = {0};
        PkgImporter.Result r = PkgImporter.importPkg(source, workBin, outDir, (done, total, stage) -> {
            long now = System.currentTimeMillis();
            if (now - lastPrint[0] > 5000 || done == total) {
                lastPrint[0] = now;
                System.out.printf("%s: %d / %d byte (%.1f%%)%n", stage, done, total,
                        total > 0 ? done * 100.0 / total : 0);
            }
        });
        raf.close();
        System.out.printf("SELESAI %s v%s files=%d dirs=%d selfs=%d plain=%d waktu=%d ms%n",
                r.titleId, r.version, r.filesWritten, r.dirsCreated, r.selfsDecrypted,
                r.plainBytes, System.currentTimeMillis() - started);
    }
}
