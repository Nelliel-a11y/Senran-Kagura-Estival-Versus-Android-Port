/* Senran v119: import update/DLC dari .zip (selain PKG + work.bin v48).
 *
 * Struktur zip yang diterima (folder pembungkus tunggal dan awalan ux0/
 * boleh ada):
 *   app/PCSE00787/<data>        \
 *   patch/PCSE00787/<data>       > lapisan data update fs/repatch/00-update
 *   addcont/PCSE00787/<id>/...  -> DLC fs/addcont0/<id>/
 *   PCSE00787/<data>             -> lapisan data update
 *   PCSE00787/addcont/<id>/...   -> DLC fs/addcont0/<id>/
 *   rePatch/PCSE00787/<data>     -> lapisan data update
 *   <data> polos (tpk/..., data/...) -> lapisan data update
 * Pembungkus boleh berisi ux0/ (wrapper/ux0/addcont/...). Id DLC
 * dinormalisasi ke huruf besar (v131): game meminta id persis seperti
 * EVDAAR0000000001 ke sceAppUtilDrmOpen, folder huruf kecil dari zip
 * terdaftar di launcher tapi tidak terlihat game di filesystem
 * case-sensitive; runtime juga mencocokkan tanpa peduli case untuk
 * folder lama yang sudah terpasang.
 * app/ dan patch/ boleh salah satu saja atau dua-duanya (urutan bebas);
 * bila file yang sama ada di app/ dan patch/, yang patch menang.
 * Title lain selain PCSE00787 ditolak seluruh impornya.
 *
 * Lapisan update kalah dari semua mod pengguna dan menang atas game
 * dasar (repatch.h: mod > 00-update > app0), bisa dimatikan/dihapus di
 * SISTEM > Update / DLC terpasang; DLC juga bisa dimatikan (folder
 * diganti nama .off-<id>, tidak terlihat game) atau dihapus di sana.
 * File kode update (eboot.bin, sce_module/, sce_sys/, .self/.suprx/
 * .elf/.sprx) dilewati dan dihitung, sama seperti import PKG update:
 * kode APK hasil recompile eboot base v1.00, eboot patch tidak bisa
 * jalan. DLC dipasang utuh kecuali file kode yang sama.
 *
 * Validasi sama seperti loader MODS (ModStore): zip-slip, jalur
 * absolut/backslash, entri duplikat (case-insensitive; app vs patch
 * untuk file yang sama bukan duplikat), dan batas ukuran ditolak.
 * Ekstraksi ke staging tersembunyi, lalu pasang dengan rename +
 * backup: gagal di tengah = keadaan lama utuh (rollback).
 *
 * v164 (log HP 2026-12-20 06:56, importer163): zip patch v1.21
 * lengkap dari Drive Nelliel masih TERENKRIPSI PFS (ada sce_pfs/),
 * tapi dipasang mentah sebagai 00-update; game membaca
 * filename.bin terenkripsi (count 4247219426), overlay mati, open
 * (null), layar hitam. Sekarang pohon berisi sce_pfs/files.db
 * dikenali: tanpa work.bin impor ditolak (EncryptedPfsException,
 * pemanggil meminta work.bin lalu mengulang; lapisan lama utuh),
 * dengan work.bin pohon didekripsi+diverifikasi ICV di staging
 * (PkgImporter.decryptPfsTree; patch memakai work.bin dasar).
 * Sebelum pasang, lapisan update divalidasi: tidak ada sce_pfs/
 * tersisa, Fnames/filename.bin (bila ada) terparse dan chunk yang
 * dirujuknya ada .bin+.tpk-nya (di lapisan baru atau app0 dasar;
 * chunk 16/255 = DLC, dikecualikan). Lapisan lama yang sudah
 * terlanjur terenkripsi/rusak dideteksi installedUpdateProblem()
 * supaya launcher mematikannya (rollback ke base) sebelum Main.
 *
 * Kelas ini murni Java (tanpa Android) supaya bisa diuji di host:
 * android-importer/host/org/projectnativ/app/AddonZipStoreTest.java. */
package org.projectnativ.app;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Random;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

public final class AddonZipStore {
    public static final String TITLE = "PCSE00787";
    static final int MAX_ENTRIES = 50000;
    static final long MAX_TOTAL_BYTES = 12L << 30;      /* 12 GiB terurai (app+patch+DLC) */
    static final long MAX_FILE_BYTES = 2L << 30;        /* 2 GiB per file (Chunk .tpk besar) */
    /* v124: paket DLC lengkap Senran >64 id (batas lama 64 menolak zip
     * sah Nelliel); 1024 jauh di atas jumlah DLC resmi, tetap terikat
     * MAX_ENTRIES/MAX_TOTAL_BYTES dan rollback atomik per DLC. */
    static final int MAX_DLCS = 1024;

    private final File fs;

    public AddonZipStore(File fsDir) { this.fs = fsDir; }

    public static final class Result {
        public int updateFiles;
        public long updateBytes;
        public boolean replacedUpdate;
        public boolean updateEnabled = true;
        public final List<String> dlcIds = new ArrayList<>();
        public int dlcFiles;
        public long dlcBytes;
        public int skippedCode;
        public int skippedOther;
        public int decryptedPfsTrees;   /* v164: pohon PFS yang didekripsi saat impor */
        public String layout = "";
    }

    /** v164: zip berisi pohon terenkripsi PFS dan work.bin belum
     *  diberikan. Bukan kegagalan akhir: pemanggil meminta work.bin
     *  (patch: work.bin game dasar; DLC: work.bin DLC itu) lalu
     *  mengulang impor yang sama. Tidak ada yang dipasang. */
    public static final class EncryptedPfsException extends IOException {
        EncryptedPfsException(String message) { super(message); }
    }

    public static final class Dlc {
        public String id;
        public boolean enabled;
    }

    /* ---------------- daftar / nyala-mati / hapus DLC ---------------- */

    private File addcontDir() { return new File(fs, "addcont0"); }

    public List<Dlc> listDlcs() {
        List<Dlc> out = new ArrayList<>();
        File[] kids = addcontDir().listFiles();
        if (kids == null) return out;
        java.util.Arrays.sort(kids);
        for (File k : kids) {
            if (!k.isDirectory()) continue;
            String n = k.getName();
            Dlc d = new Dlc();
            if (n.startsWith(".off-") && dlcIdOk(n.substring(5))) {
                d.id = n.substring(5); d.enabled = false;
            } else if (dlcIdOk(n)) {
                d.id = n; d.enabled = true;
            } else continue;
            out.add(d);
        }
        return out;
    }

    public void setDlcEnabled(String id, boolean on) throws IOException {
        if (!dlcIdOk(id)) throw new IOException("id DLC tidak valid: " + id);
        File dir = new File(addcontDir(), id);
        File off = new File(addcontDir(), ".off-" + id);
        File from = on ? off : dir, to = on ? dir : off;
        if (to.isDirectory()) return;   /* sudah dalam keadaan itu */
        if (!from.isDirectory()) throw new IOException("DLC tidak ditemukan: " + id);
        if (!from.renameTo(to)) throw new IOException("DLC tidak bisa " + (on ? "dinyalakan" : "dimatikan") + ": " + id);
    }

    public void deleteDlc(String id) throws IOException {
        if (!dlcIdOk(id)) throw new IOException("id DLC tidak valid: " + id);
        File dir = new File(addcontDir(), id);
        File off = new File(addcontDir(), ".off-" + id);
        File target = dir.isDirectory() ? dir : off;
        if (!target.isDirectory()) throw new IOException("DLC tidak ditemukan: " + id);
        File trash = new File(addcontDir(), ".trash-" + rand());
        if (!target.renameTo(trash)) throw new IOException("DLC tidak bisa dihapus: " + id);
        ModStore.deleteTree(trash);
    }

    static boolean dlcIdOk(String id) {
        if (id == null || id.isEmpty() || id.length() > 16) return false;
        for (int i = 0; i < id.length(); i++) {
            char c = id.charAt(i);
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
                    || (c >= '0' && c <= '9') || c == '_')) return false;
        }
        return true;
    }

    /* ---------------- impor zip ---------------- */

    private static final class Plan {
        String srcRel;      /* jalur di staging mentah */
        String destRel;     /* jalur tujuan (relatif lapisan update / folder DLC) */
        String dlcId;       /* null = lapisan update */
        int rank;           /* app=1, patch/bare=2 */
        long bytes;
    }

    public Result importZip(InputStream in) throws IOException {
        return importZip(in, null);
    }

    /** v164: workBin hanya dipakai bila zip berisi pohon terenkripsi
     *  PFS (sce_pfs/); zip terdekripsi biasa mengabaikannya. */
    public Result importZip(InputStream in, byte[] workBin) throws IOException {
        if (in == null) throw new IOException("file zip tidak bisa dibuka");
        fs.mkdirs();
        if (!fs.isDirectory()) throw new IOException("folder game tidak bisa dibuat");
        String tag = rand();
        File raw = new File(fs, ".addon-zip-raw-" + tag);
        File built = new File(fs, ".addon-zip-new-" + tag);
        try {
            List<String> paths = extract(in, raw);
            List<Plan> plans = classify(paths, raw);
            /* v124: tolak >MAX_DLCS sebelum membangun staging (hemat waktu/
             * ruang); cek akhir di bawah tetap sebagai pengaman. */
            Set<String> plannedDlcs = new HashSet<>();
            for (Plan p : plans) if (p.dlcId != null) plannedDlcs.add(p.dlcId);
            if (plannedDlcs.size() > MAX_DLCS)
                throw new IOException("terlalu banyak DLC di zip (>" + MAX_DLCS + ")");
            Result r = new Result();
            r.layout = lastLayout;
            r.skippedOther = lastSkippedOther;

            /* v164: kelompokkan per pohon sumber (app / patch / tiap DLC).
             * Pohon berisi sce_pfs/files.db masih terenkripsi: dekripsi di
             * staging dengan work.bin, atau tolak sebelum apa pun dipasang
             * (lapisan lama utuh). Urutan rank menaik: patch menimpa app. */
            Map<String, List<Plan>> trees = new java.util.LinkedHashMap<>();
            for (Plan p : plans) {
                String key = (p.dlcId == null ? "" : p.dlcId) + "\n" + p.rank + "\n" + srcRootOf(p);
                trees.computeIfAbsent(key, k -> new ArrayList<>()).add(p);
            }
            List<List<Plan>> ordered = new ArrayList<>(trees.values());
            ordered.sort((a, b) -> Integer.compare(a.get(0).rank, b.get(0).rank));
            Map<String, Integer> destRank = new HashMap<>();
            for (List<Plan> tree : ordered) {
                Plan first = tree.get(0);
                File dstRoot = first.dlcId == null ? new File(built, "update")
                        : new File(built, "dlc-" + first.dlcId);
                boolean pfs = false, pfsPartial = false;
                for (Plan p : tree) {
                    String d = p.destRel.toLowerCase(Locale.ROOT);
                    if (d.equals("sce_pfs/files.db")) pfs = true;
                    else if (d.startsWith("sce_pfs/")) pfsPartial = true;
                }
                if (pfs || pfsPartial) {
                    if (!pfs)
                        throw new IOException("zip berisi sce_pfs/ tanpa files.db; "
                                + "pohon terenkripsi tidak lengkap, tidak dipasang.");
                    if (workBin == null)
                        throw new EncryptedPfsException("Zip ini masih terenkripsi PFS "
                                + "(ada sce_pfs/), belum terdekripsi. Pilih work.bin pasangannya "
                                + "untuk mendekripsinya di HP ini — untuk patch/update pakai "
                                + "work.bin game dasar, untuk DLC pakai work.bin DLC itu. "
                                + "Tanpa dekripsi file-nya tidak bisa dibaca game.");
                    try {
                        PkgImporter.Result dec = PkgImporter.decryptPfsTree(
                                new File(raw, srcRootOf(first)), workBin, dstRoot,
                                first.dlcId == null ? PkgImporter.Kind.UPDATE
                                        : PkgImporter.Kind.DLC, null);
                        r.skippedCode += dec.filesSkipped;
                        r.decryptedPfsTrees++;
                    } catch (PkgImporter.ImportException e) {
                        throw new IOException(e.getMessage());
                    } catch (IOException e) {
                        throw e;
                    } catch (Exception e) {
                        throw new IOException("Dekripsi PFS gagal: " + e.getMessage());
                    }
                    continue;
                }
                for (Plan p : tree) {
                    boolean code = ModStore.isCodeFile(p.destRel)
                            || (p.dlcId == null && p.destRel.toLowerCase(Locale.ROOT).startsWith("sce_sys/"));
                    if (code) { r.skippedCode++; continue; }
                    String key = (p.dlcId == null ? "" : p.dlcId.toLowerCase(Locale.ROOT) + "\n")
                            + p.destRel.toLowerCase(Locale.ROOT);
                    Integer oldRank = destRank.get(key);
                    if (oldRank != null && oldRank == p.rank)
                        throw new IOException("entri duplikat di zip: " + p.srcRel);
                    destRank.put(key, p.rank);
                    File dst = new File(dstRoot, p.destRel);
                    String canon = dst.getCanonicalPath();
                    if (!canon.startsWith(dstRoot.getCanonicalPath() + File.separator))
                        throw new IOException("jalur zip keluar folder tujuan: " + p.srcRel);
                    dst.getParentFile().mkdirs();
                    if (dst.isFile() && !dst.delete())
                        throw new IOException("file zip tidak bisa dipasang: " + p.srcRel);
                    File src = new File(raw, p.srcRel);
                    if (!src.renameTo(dst)) throw new IOException("file zip tidak bisa dipasang: " + p.srcRel);
                }
            }

            /* hitung hasil akhir staging apa adanya (app tertimpa patch
             * tidak dihitung dua kali) + validasi sebelum aktif. */
            long[] upd = countTree(new File(built, "update"));
            r.updateFiles = (int) upd[0];
            r.updateBytes = upd[1];
            for (String id : plannedDlcs) {
                long[] c = countTree(new File(built, "dlc-" + id));
                if (c[0] == 0) continue;
                r.dlcIds.add(id);
                r.dlcFiles += (int) c[0];
                r.dlcBytes += c[1];
            }
            if (r.updateFiles == 0 && r.dlcFiles == 0)
                throw new IOException("zip tidak berisi file data update/DLC"
                        + (r.skippedCode > 0 ? " (hanya file kode, yang dilewati)" : ""));
            if (r.dlcIds.size() > MAX_DLCS) throw new IOException("terlalu banyak DLC di zip (>" + MAX_DLCS + ")");
            java.util.Collections.sort(r.dlcIds);
            if (r.updateFiles > 0) validateUpdateTree(new File(built, "update"), new File(fs, "app0"));
            for (String id : r.dlcIds) {
                if (new File(built, "dlc-" + id + "/sce_pfs").isDirectory())
                    throw new IOException("DLC " + id + " masih berisi sce_pfs/; tidak dipasang.");
            }
            install(built, r, tag);
            return r;
        } finally {
            ModStore.deleteTree(raw);
            ModStore.deleteTree(built);
        }
    }

    /** Akar pohon sumber sebuah plan di staging mentah: srcRel tanpa
     *  segmen destRel di ekornya (destRel selalu akhiran srcRel). */
    private static String srcRootOf(Plan p) {
        String[] src = p.srcRel.split("/");
        int destSegs = p.destRel.split("/").length;
        if (src.length <= destSegs) return "";
        return String.join("/", java.util.Arrays.copyOf(src, src.length - destSegs));
    }

    private static long[] countTree(File root) {
        long[] out = {0, 0};
        File[] kids = root.listFiles();
        if (kids == null) return out;
        for (File k : kids) {
            if (k.isDirectory()) {
                long[] c = countTree(k);
                out[0] += c[0];
                out[1] += c[1];
            } else if (k.isFile()) {
                out[0]++;
                out[1] += k.length();
            }
        }
        return out;
    }

    /* ---------------- validasi lapisan update (v164) ---------------- */

    /** Masalah pada lapisan 00-update yang sudah terpasang, atau null
     *  bila tidak ada / sehat. Dipakai launcher untuk mematikan lapisan
     *  terenkripsi/rusak sebelum Main (rollback ke base, file tidak
     *  dihapus) — kasus Nelliel 2026-12-20: layer PFS mentah ON membuat
     *  game tidak bisa dibuka sama sekali. */
    public String installedUpdateProblem() {
        File update = new File(new File(fs, "repatch"), ModStore.UPDATE_DIR);
        if (!update.isDirectory()) return null;
        if (new File(update, "sce_pfs/files.db").isFile())
            return "lapisan update masih terenkripsi PFS (sce_pfs/ ada, file belum terdekripsi)";
        try {
            validateUpdateTree(update, new File(fs, "app0"));
            return null;
        } catch (IOException e) {
            return e.getMessage();
        }
    }

    /** Tolak lapisan update yang pasti membuat game gagal boot:
     *  sce_pfs/ tersisa, Fnames/filename.bin tidak terparse (terenkripsi
     *  atau rusak), atau chunk yang dirujuk filename.bin tidak punya
     *  .bin/.tpk di lapisan ini maupun app0 dasar. Chunk 16/255 adalah
     *  slot DLC (addcont), bukan file tpk, jadi dikecualikan. */
    static void validateUpdateTree(File update, File app0) throws IOException {
        if (new File(update, "sce_pfs").isDirectory())
            throw new IOException("lapisan update masih berisi sce_pfs/ (terenkripsi PFS); "
                    + "impor ulang dengan work.bin supaya terdekripsi.");
        File fnames = findChildIgnoreCase(new File(update, "Fnames"), "filename.bin");
        if (fnames == null) {
            File fnDir = findChildIgnoreCase(update, "Fnames");
            if (fnDir != null) fnames = findChildIgnoreCase(fnDir, "filename.bin");
        }
        if (fnames == null) return;   /* lapisan parsial tanpa indeks: sah */
        if (fnames.length() > (16L << 20))
            throw new IOException("Fnames/filename.bin terlalu besar (" + fnames.length()
                    + " byte); lapisan update tidak dipasang.");
        byte[] d = java.nio.file.Files.readAllBytes(fnames.toPath());
        long count = d.length >= 8 ? u32le(d, 4) : 0;
        if (d.length < 8 || count < 1 || count > 100000 || 8 + count * 8 > d.length)
            throw new IOException("Fnames/filename.bin rusak/terenkripsi (count " + count
                    + ", " + d.length + " byte); lapisan update tidak dipasang. "
                    + "Bila zip-nya dari dump terenkripsi, impor ulang dan pilih work.bin-nya.");
        Set<Integer> chunks = new HashSet<>();
        for (int i = 0; i < count; i++) {
            long nameOff = u32le(d, 8 + i * 8);
            long val = u32le(d, 12 + i * 8);
            if (nameOff >= d.length)
                throw new IOException("Fnames/filename.bin rusak (offset nama di luar file); "
                        + "lapisan update tidak dipasang.");
            int end = (int) nameOff;
            while (end < d.length && d[end] != 0) end++;
            if (end == d.length || end == nameOff)
                throw new IOException("Fnames/filename.bin rusak (nama entri tidak valid); "
                        + "lapisan update tidak dipasang.");
            for (int j = (int) nameOff; j < end; j++) {
                int c = d[j] & 0xFF;
                if (c < 0x20 || c > 0x7E || c == '\\')
                    throw new IOException("Fnames/filename.bin rusak/terenkripsi (nama entri "
                            + "bukan path teks); lapisan update tidak dipasang.");
            }
            chunks.add((int) ((val >> 8) & 0xFF));
        }
        for (int chunk : chunks) {
            if (chunk == 16 || chunk == 255) continue;   /* slot DLC */
            String bin = String.format(Locale.ROOT, "Chunk%02d.bin", chunk);
            String tpk = String.format(Locale.ROOT, "Chunk%02d.tpk", chunk);
            File binFile = findInTpk(update, bin);
            if (binFile == null) binFile = findInTpk(app0, bin);
            File tpkFile = findInTpk(update, tpk);
            if (tpkFile == null) tpkFile = findInTpk(app0, tpk);
            if (binFile == null || tpkFile == null)
                throw new IOException("filename.bin merujuk " + tpk + " tapi file "
                        + (binFile == null ? bin : tpk) + " tidak ada di update maupun game dasar; "
                        + "lapisan update tidak dipasang (zip tidak lengkap?).");
            if (binFile.length() > (16L << 20))
                throw new IOException(bin + " terlalu besar; lapisan update tidak dipasang.");
            byte[] b = java.nio.file.Files.readAllBytes(binFile.toPath());
            long binCount = b.length >= 16 ? u64le(b, 8) : -1;
            if (b.length < 16 || binCount < 0 || binCount > 100000 || 16 + binCount * 16 > b.length)
                throw new IOException(bin + " rusak/terenkripsi (count " + binCount + ", "
                        + b.length + " byte); lapisan update tidak dipasang.");
        }
    }

    private static File findInTpk(File root, String name) {
        File tpk = findChildIgnoreCase(root, "tpk");
        return tpk == null ? null : findChildIgnoreCase(tpk, name);
    }

    private static File findChildIgnoreCase(File dir, String name) {
        if (dir == null || !dir.isDirectory()) return null;
        File direct = new File(dir, name);
        if (direct.exists()) return direct;
        File[] kids = dir.listFiles();
        if (kids != null) for (File k : kids)
            if (k.getName().equalsIgnoreCase(name)) return k;
        return null;
    }

    private static long u32le(byte[] b, int o) {
        return (b[o] & 0xFFL) | ((b[o + 1] & 0xFFL) << 8)
                | ((b[o + 2] & 0xFFL) << 16) | ((b[o + 3] & 0xFFL) << 24);
    }

    private static long u64le(byte[] b, int o) {
        return u32le(b, o) | (u32le(b, o + 4) << 32);
    }

    /** Pasang staging jadi lapisan update + DLC, atomik per tujuan dengan
     *  rollback semua bila satu gagal. Keadaan nyala/mati lama dipertahankan. */
    private void install(File built, Result r, String tag) throws IOException {
        List<File[]> done = new ArrayList<>();   /* [tujuan, backup atau null] */
        try {
            File updateNew = new File(built, "update");
            if (r.updateFiles > 0) {
                File repatch = new File(fs, "repatch");
                repatch.mkdirs();
                File dest = new File(repatch, ModStore.UPDATE_DIR);
                r.replacedUpdate = dest.isDirectory();
                r.updateEnabled = !new File(repatch, ModStore.UPDATE_DIR + ".off").isFile();
                swap(updateNew, dest, tag, done);
            }
            for (String id : r.dlcIds) {
                addcontDir().mkdirs();
                File on = new File(addcontDir(), id);
                File off = new File(addcontDir(), ".off-" + id);
                File dest = off.isDirectory() && !on.isDirectory() ? off : on;
                /* v131: folder lama beda case (impor sebelum normalisasi huruf
                 * besar) diganti di tempatnya, bukan ditinggal sebagai duplikat
                 * di samping folder baru. */
                if (!dest.isDirectory()) {
                    File[] kids = addcontDir().listFiles();
                    if (kids != null) for (File k : kids) {
                        String n = k.getName();
                        if (k.isDirectory() && (n.equalsIgnoreCase(id)
                                || n.equalsIgnoreCase(".off-" + id))) { dest = k; break; }
                    }
                }
                swap(new File(built, "dlc-" + id), dest, tag, done);
            }
        } catch (IOException e) {
            for (int i = done.size() - 1; i >= 0; i--) {
                File dest = done.get(i)[0], backup = done.get(i)[1];
                ModStore.deleteTree(dest);
                if (backup != null) backup.renameTo(dest);
            }
            throw e;
        }
        for (File[] d : done) if (d[1] != null) ModStore.deleteTree(d[1]);
    }

    private void swap(File staging, File dest, String tag, List<File[]> done) throws IOException {
        File backup = null;
        if (dest.isDirectory()) {
            backup = new File(dest.getParentFile(), ".old-" + tag + "-" + dest.getName());
            ModStore.deleteTree(backup);
            if (!dest.renameTo(backup)) throw new IOException("lapisan lama tidak bisa dipindah: " + dest.getName());
        }
        if (!staging.renameTo(dest)) {
            if (backup != null) backup.renameTo(dest);
            throw new IOException("lapisan baru tidak bisa dipasang: " + dest.getName());
        }
        done.add(new File[] {dest, backup});
    }

    /* ---------------- ekstraksi + klasifikasi ---------------- */

    private List<String> extract(InputStream in, File staging) throws IOException {
        if (!staging.mkdirs()) throw new IOException("folder staging tidak bisa dibuat");
        Set<String> seen = new HashSet<>();
        List<String> paths = new ArrayList<>();
        long total = 0;
        int entries = 0;
        byte[] buf = new byte[65536];
        try (ZipInputStream zip = new ZipInputStream(in)) {
            ZipEntry e;
            while ((e = zip.getNextEntry()) != null) {
                if (++entries > MAX_ENTRIES)
                    throw new IOException("zip berisi terlalu banyak entri (>" + MAX_ENTRIES + ")");
                String rawName = e.getName();
                String rel = ModStore.normalizeEntry(rawName);
                if (rel == null) continue;                    /* entri folder / kosong */
                if (!seen.add(rel.toLowerCase(Locale.ROOT)))
                    throw new IOException("entri duplikat di zip: " + rawName);
                File dst = new File(staging, rel);
                if (!dst.getCanonicalPath().startsWith(staging.getCanonicalPath() + File.separator))
                    throw new IOException("jalur zip keluar folder staging: " + rawName);
                dst.getParentFile().mkdirs();
                long fileBytes = 0;
                try (OutputStream out = new FileOutputStream(dst)) {
                    int k;
                    while ((k = zip.read(buf)) > 0) {
                        fileBytes += k; total += k;
                        if (fileBytes > MAX_FILE_BYTES)
                            throw new IOException("file di zip terlalu besar (>" + (MAX_FILE_BYTES >> 30) + " GB): " + rawName);
                        if (total > MAX_TOTAL_BYTES)
                            throw new IOException("zip terlalu besar setelah diurai (>" + (MAX_TOTAL_BYTES >> 30) + " GB)");
                        out.write(buf, 0, k);
                    }
                }
                paths.add(rel);
            }
        }
        if (paths.isEmpty()) throw new IOException("zip kosong / bukan file zip yang valid");
        return paths;
    }

    private List<Plan> classify(List<String> paths, File raw) throws IOException {
        /* lepas awalan ux0/ dan satu folder pembungkus yang berisi
         * app/patch/addcont/rePatch/ux0 (v131: wrapper/ux0/... dulu lolos
         * sebagai data polos dan mendarat jadi lapisan update sampah) */
        List<String> rels = new ArrayList<>();
        for (String p : paths) rels.add(stripPrefix(p, "ux0/"));
        String wrapper = wrapperOf(rels);
        if (wrapper != null) {
            List<String> stripped = new ArrayList<>();
            for (String p : rels) stripped.add(stripPrefix(
                    p.startsWith(wrapper) ? p.substring(wrapper.length()) : p, "ux0/"));
            rels = stripped;
        }
        boolean structured = false;
        for (String p : rels) {
            String top = topOf(p).toLowerCase(Locale.ROOT);
            if (top.equals("app") || top.equals("patch") || top.equals("addcont")
                    || top.equals("repatch") || top.equalsIgnoreCase(TITLE)) structured = true;
        }
        List<Plan> plans = new ArrayList<>();
        Set<String> layout = new HashSet<>();
        int skippedOther = 0;
        for (int i = 0; i < rels.size(); i++) {
            String p = rels.get(i);
            String[] seg = p.split("/");
            String top = seg[0].toLowerCase(Locale.ROOT);
            Plan plan = new Plan();
            plan.srcRel = paths.get(i);
            plan.bytes = new File(raw, plan.srcRel).length();
            if (top.equals("app") || top.equals("patch")) {
                plan.rank = top.equals("app") ? 1 : 2;
                layout.add(top);
                plan.destRel = joinFrom(seg, titleChecked(seg, 1, p));
            } else if (top.equals("addcont")) {
                int at = titleChecked(seg, 1, p);
                dlcPlan(plan, seg, at, p);
                layout.add("addcont");
            } else if (top.equals("repatch")) {
                /* rePatch/<title>/<data> = lapisan data update (v131; dulu
                 * mendarat sebagai data polos rePatch/PCSE00787/... di dalam
                 * lapisan update, tidak pernah terbaca game) */
                int at = titleChecked(seg, 1, p);
                plan.rank = 2;
                layout.add("repatch");
                if (at < seg.length && seg[at].equalsIgnoreCase("addcont")) {
                    dlcPlan(plan, seg, at + 1, p);
                } else plan.destRel = joinFrom(seg, at);
            } else if (seg[0].equalsIgnoreCase(TITLE)) {
                plan.rank = 2;
                layout.add("title");
                if (seg.length > 1 && seg[1].equalsIgnoreCase("addcont")) {
                    dlcPlan(plan, seg, 2, p);
                } else if (seg.length > 1 && (seg[1].equalsIgnoreCase("app")
                        || seg[1].equalsIgnoreCase("patch"))) {
                    plan.rank = seg[1].equalsIgnoreCase("app") ? 1 : 2;
                    plan.destRel = joinFrom(seg, titleChecked(seg, 2, p));
                } else plan.destRel = joinFrom(seg, 1);
            } else if (isTitle(seg[0])) {
                throw new IOException("zip ini untuk title " + seg[0] + ", bukan " + TITLE + ": " + p);
            } else if (!structured) {
                plan.rank = 2;
                layout.add("bare");
                plan.destRel = p;
            } else if (seg.length == 1) {
                skippedOther++;   /* file lepas di akar (readme dsb) di samping app/patch */
                continue;
            } else {
                throw new IOException("struktur zip tidak dikenal (harapkan app/, patch/, addcont/): " + p);
            }
            if (plan.destRel.isEmpty())
                throw new IOException("entri zip tanpa file data: " + p);
            plans.add(plan);
        }
        if (plans.isEmpty()) throw new IOException("zip tidak berisi file data update/DLC");
        /* layout + skippedOther diteruskan lewat plan pertama? tidak: simpan di field sementara */
        lastLayout = String.join("+", new java.util.TreeSet<>(layout));
        lastSkippedOther = skippedOther;
        return plans;
    }

    /** Plan DLC dari seg[at]=<id>, sisanya file di dalam folder DLC itu.
     *  Id dinormalisasi huruf besar (v131, lihat komentar kelas). */
    private void dlcPlan(Plan plan, String[] seg, int at, String path) throws IOException {
        if (at + 1 > seg.length - 1)
            throw new IOException("struktur addcont tidak lengkap (butuh addcont/" + TITLE + "/<id>/...): " + path);
        if (!dlcIdOk(seg[at]))
            throw new IOException("id DLC tidak valid (1-16 huruf/angka/_): " + path);
        plan.dlcId = seg[at].toUpperCase(Locale.ROOT);
        plan.rank = 2;
        plan.destRel = joinFrom(seg, at + 1);
    }

    /* hasil samping classify untuk Result (importZip satu-satunya pemanggil) */
    private String lastLayout = "";
    private int lastSkippedOther;

    /** Indeks segmen sesudah title bila ada; title lain ditolak. */
    private int titleChecked(String[] seg, int at, String path) throws IOException {
        if (at < seg.length && seg[at].equalsIgnoreCase(TITLE)) return at + 1;
        if (at < seg.length && isTitle(seg[at]))
            throw new IOException("zip ini untuk title " + seg[at] + ", bukan " + TITLE + ": " + path);
        return at;
    }

    static boolean isTitle(String s) {
        if (s == null || s.length() != 9) return false;
        for (int i = 0; i < 4; i++) if (!Character.isLetter(s.charAt(i))) return false;
        for (int i = 4; i < 9; i++) if (!Character.isDigit(s.charAt(i))) return false;
        return true;
    }

    private String wrapperOf(List<String> rels) {
        String top = null;
        for (String p : rels) {
            int slash = p.indexOf('/');
            if (slash < 0) return null;
            String t = p.substring(0, slash);
            if (top == null) top = t;
            else if (!top.equals(t)) return null;
        }
        if (top == null) return null;
        String low = top.toLowerCase(Locale.ROOT);
        if (low.equals("app") || low.equals("patch") || low.equals("addcont")
                || low.equals("repatch") || low.equalsIgnoreCase(TITLE)) return null;
        for (String p : rels) {
            String[] seg = p.split("/");
            if (seg.length > 1) {
                String second = seg[1].toLowerCase(Locale.ROOT);
                if (second.equals("app") || second.equals("patch") || second.equals("addcont")
                        || second.equals("repatch") || second.equals("ux0")
                        || seg[1].equalsIgnoreCase(TITLE))
                    return top + "/";
            }
        }
        return null;
    }

    private static String stripPrefix(String p, String prefix) {
        return p.toLowerCase(Locale.ROOT).startsWith(prefix) ? p.substring(prefix.length()) : p;
    }

    private static String topOf(String p) {
        int slash = p.indexOf('/');
        return slash < 0 ? p : p.substring(0, slash);
    }

    private static String joinFrom(String[] seg, int at) {
        StringBuilder sb = new StringBuilder();
        for (int i = at; i < seg.length; i++) {
            if (sb.length() > 0) sb.append('/');
            sb.append(seg[i]);
        }
        return sb.toString();
    }

    private static final Random RNG = new Random();
    private static String rand() {
        return Long.toHexString(System.nanoTime()) + Integer.toHexString(RNG.nextInt(0xffff));
    }
}
