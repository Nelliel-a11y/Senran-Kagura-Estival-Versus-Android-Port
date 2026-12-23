/* Senran v119: host test AddonZipStore (import update/DLC .zip).
 * javac -d /tmp/addontest src/.../VitaKeys.java src/.../ModStore.java
 *   src/.../PkgImporter.java src/.../AddonZipStore.java host/.../AddonZipStoreTest.java
 * java -cp /tmp/addontest org.projectnativ.app.AddonZipStoreTest */
package org.projectnativ.app;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

public final class AddonZipStoreTest {
    static int checks, failed;
    static void check(boolean c, String what) {
        checks++;
        if (!c) { failed++; System.out.println("FAIL " + what); }
    }
    static byte[] zip(String... nameData) throws IOException {
        ByteArrayOutputStream bos = new ByteArrayOutputStream();
        try (ZipOutputStream z = new ZipOutputStream(bos)) {
            for (int i = 0; i < nameData.length; i += 2) {
                z.putNextEntry(new ZipEntry(nameData[i]));
                z.write(nameData[i + 1].getBytes(StandardCharsets.UTF_8));
                z.closeEntry();
            }
        }
        return bos.toByteArray();
    }
    static String read(File f) throws IOException {
        return f.isFile() ? new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8) : "(none)";
    }
    static void expectFail(AddonZipStore store, byte[] z, String what) {
        try {
            store.importZip(new ByteArrayInputStream(z));
            check(false, what + " (should fail)");
        } catch (IOException e) {
            check(true, what);
        }
    }
    /* v164 helpers: zip dari byte mentah + indeks Chunk minimal yang sah */
    static byte[] zipBytes(Object... nameData) throws IOException {
        ByteArrayOutputStream bos = new ByteArrayOutputStream();
        try (ZipOutputStream z = new ZipOutputStream(bos)) {
            for (int i = 0; i < nameData.length; i += 2) {
                z.putNextEntry(new ZipEntry((String) nameData[i]));
                Object v = nameData[i + 1];
                z.write(v instanceof byte[] ? (byte[]) v
                        : ((String) v).getBytes(StandardCharsets.UTF_8));
                z.closeEntry();
            }
        }
        return bos.toByteArray();
    }
    static byte[] gunzipB64(String b64) throws IOException {
        try (java.util.zip.GZIPInputStream g = new java.util.zip.GZIPInputStream(
                new ByteArrayInputStream(java.util.Base64.getDecoder().decode(b64)))) {
            return g.readAllBytes();
        }
    }
    static void put32(byte[] b, int o, long v) {
        for (int i = 0; i < 4; i++) b[o + i] = (byte) (v >> (8 * i));
    }
    /* filename.bin 1 entri (Ui/test.cat -> chunk, index 0) */
    static byte[] filenameBin(int chunk) {
        byte[] name = "Ui/test.cat\0".getBytes(StandardCharsets.UTF_8);
        byte[] d = new byte[16 + name.length];
        put32(d, 0, 0x00010001L);
        put32(d, 4, 1);
        put32(d, 8, 16);
        put32(d, 12, (long) chunk << 8);
        System.arraycopy(name, 0, d, 16, name.length);
        return d;
    }
    /* ChunkXX.bin 1 entri (size 4, offset 0) */
    static byte[] chunkBin() {
        byte[] d = new byte[32];
        put32(d, 0, 1);
        put32(d, 4, 1);
        put32(d, 8, 1);
        put32(d, 16, 4);
        return d;
    }

    public static void main(String[] args) throws Exception {
        File fs = Files.createTempDirectory("addonzip-test").toFile();
        new File(fs, "app0/data").mkdirs();
        try (FileOutputStream o = new FileOutputStream(new File(fs, "app0/data/a.cpk"))) {
            o.write("ORIGINAL".getBytes(StandardCharsets.UTF_8));
        }
        /* mod pengguna yang sudah ada: tidak boleh disentuh import zip */
        new File(fs, "repatch/010-user/data").mkdirs();
        try (FileOutputStream o = new FileOutputStream(new File(fs, "repatch/010-user/data/a.cpk"))) {
            o.write("MOD".getBytes(StandardCharsets.UTF_8));
        }
        AddonZipStore store = new AddonZipStore(fs);

        /* app + patch: patch menang, kode dilewati, readme akar dilewati */
        AddonZipStore.Result r = store.importZip(new ByteArrayInputStream(zip(
                "app/PCSE00787/data/a.cpk", "APP",
                "app/PCSE00787/data/only_app.cpk", "ONLYAPP",
                "app/PCSE00787/eboot.bin", "CODE",
                "patch/PCSE00787/data/a.cpk", "PATCH",
                "patch/PCSE00787/tpk/Chunk16.tpk", "CHUNK16",
                "patch/PCSE00787/sce_module/libx.suprx", "CODE2",
                "patch/PCSE00787/sce_sys/param.sfo", "SFO",
                "readme.txt", "hi")));
        check(r.updateFiles == 3, "app+patch: 3 data files, got " + r.updateFiles);
        check(r.skippedCode == 3, "app+patch: 3 code skipped, got " + r.skippedCode);
        check(r.skippedOther == 1, "app+patch: readme skipped");
        check("app+patch".equals(r.layout), "layout app+patch, got " + r.layout);
        check(!r.replacedUpdate && r.updateEnabled, "first update layer, enabled");
        check("PATCH".equals(read(new File(fs, "repatch/00-update/data/a.cpk"))), "patch wins over app");
        check("ONLYAPP".equals(read(new File(fs, "repatch/00-update/data/only_app.cpk"))), "app-only file kept");
        check("CHUNK16".equals(read(new File(fs, "repatch/00-update/tpk/Chunk16.tpk"))), "patch chunk kept");
        check(!new File(fs, "repatch/00-update/eboot.bin").exists(), "eboot not installed");
        check("ORIGINAL".equals(read(new File(fs, "app0/data/a.cpk"))), "base app0 untouched");
        check("MOD".equals(read(new File(fs, "repatch/010-user/data/a.cpk"))), "user mod untouched");

        /* patch saja mengganti lapisan lama; keadaan MATI dipertahankan */
        new File(fs, "repatch/00-update.off").createNewFile();
        r = store.importZip(new ByteArrayInputStream(zip(
                "patch/PCSE00787/data/a.cpk", "PATCH2")));
        check(r.replacedUpdate && !r.updateEnabled, "replace keeps OFF state");
        check("PATCH2".equals(read(new File(fs, "repatch/00-update/data/a.cpk"))), "replaced layer content");
        check(!new File(fs, "repatch/00-update/data/only_app.cpk").exists(), "old layer fully replaced");
        new File(fs, "repatch/00-update.off").delete();

        /* addcont: DLC terpasang, bisa dimatikan/dinyalakan/dihapus */
        r = store.importZip(new ByteArrayInputStream(zip(
                "addcont/PCSE00787/DLC001/data/x.cpk", "DLCX",
                "addcont/PCSE00787/DLC001/sce_sys/param.sfo", "DLCSFO",
                "addcont/PCSE00787/DLC002/data/y.cpk", "DLCY")));
        check(r.dlcIds.size() == 2 && r.dlcFiles == 3, "addcont: 2 DLC, 3 files");
        check("DLCX".equals(read(new File(fs, "addcont0/DLC001/data/x.cpk"))), "DLC file installed");
        check(new File(fs, "addcont0/DLC001/sce_sys/param.sfo").isFile(), "DLC sce_sys kept");
        check(store.listDlcs().size() == 2, "listDlcs 2");
        store.setDlcEnabled("DLC001", false);
        check(!new File(fs, "addcont0/DLC001").exists() && new File(fs, "addcont0/.off-DLC001").isDirectory(),
                "DLC off renames folder");
        check(store.listDlcs().stream().anyMatch(d -> d.id.equals("DLC001") && !d.enabled), "off DLC listed");
        /* impor ulang DLC yang mati: tetap mati, isi baru */
        store.importZip(new ByteArrayInputStream(zip("addcont/PCSE00787/DLC001/data/x.cpk", "DLCX2")));
        check("DLCX2".equals(read(new File(fs, "addcont0/.off-DLC001/data/x.cpk"))), "reimport keeps DLC off");
        store.setDlcEnabled("DLC001", true);
        check("DLCX2".equals(read(new File(fs, "addcont0/DLC001/data/x.cpk"))), "DLC back on");
        store.deleteDlc("DLC002");
        check(store.listDlcs().size() == 1, "DLC deleted");

        /* pembungkus tunggal + ux0/ */
        r = store.importZip(new ByteArrayInputStream(zip(
                "SenranUpdate/patch/PCSE00787/data/a.cpk", "WRAPPED")));
        check("WRAPPED".equals(read(new File(fs, "repatch/00-update/data/a.cpk"))), "wrapper folder stripped");
        r = store.importZip(new ByteArrayInputStream(zip(
                "ux0/patch/PCSE00787/data/a.cpk", "UX0")));
        check("UX0".equals(read(new File(fs, "repatch/00-update/data/a.cpk"))), "ux0/ prefix stripped");

        /* data polos + folder title polos */
        r = store.importZip(new ByteArrayInputStream(zip("tpk/Chunk00.tpk", "BARE")));
        check("BARE".equals(read(new File(fs, "repatch/00-update/tpk/Chunk00.tpk"))), "bare data layer");
        r = store.importZip(new ByteArrayInputStream(zip("PCSE00787/data/a.cpk", "TITLE")));
        check("TITLE".equals(read(new File(fs, "repatch/00-update/data/a.cpk"))), "bare title folder");

        /* penolakan: keadaan lama harus utuh */
        expectFail(store, zip("patch/PCSE00123/data/a.cpk", "WRONG"), "wrong title refused");
        expectFail(store, zip("../evil.txt", "x"), "zip-slip refused");
        expectFail(store, zip("patch/PCSE00787/../../evil.txt", "x"), "nested zip-slip refused");
        expectFail(store, zip("/abs.txt", "x"), "absolute path refused");
        expectFail(store, zip("patch\\PCSE00787\\data\\a.cpk", "x"), "backslash refused");
        expectFail(store, zip("patch/PCSE00787/data/a.cpk", "1", "patch/PCSE00787/DATA/A.CPK", "2"),
                "duplicate (case-insensitive) refused");
        expectFail(store, zip("patch/PCSE00787/eboot.bin", "CODE"), "code-only zip refused");
        expectFail(store, zip("addcont/PCSE00787/TOOLONGDLCID12345/data/x.cpk", "x"), "bad DLC id refused");
        expectFail(store, zip("random/folder/file.txt", "x", "patch/PCSE00787/data/a.cpk", "y"),
                "unknown folder beside patch refused");
        expectFail(store, new byte[0], "empty zip refused");
        check("TITLE".equals(read(new File(fs, "repatch/00-update/data/a.cpk"))),
                "failed imports leave old layer intact");
        check("DLCX2".equals(read(new File(fs, "addcont0/DLC001/data/x.cpk"))),
                "failed imports leave DLC intact");

        /* v124: paket DLC lengkap >64 id harus diterima (batas lama 64
         * menolak zip sah); 200 DLC terpasang + terdaftar, >1024 ditolak
         * tanpa mengubah yang sudah terpasang. */
        {
            String[] many = new String[200 * 2];
            for (int i = 0; i < 200; i++) {
                many[i * 2] = String.format("addcont/PCSE00787/DLC%03d/data/x.cpk", i);
                many[i * 2 + 1] = "D" + i;
            }
            r = store.importZip(new ByteArrayInputStream(zip(many)));
            check(r.dlcIds.size() == 200 && r.dlcFiles == 200, "200 DLC accepted, got " + r.dlcIds.size());
            check("D199".equals(read(new File(fs, "addcont0/DLC199/data/x.cpk"))), "200th DLC installed");
            check(store.listDlcs().size() >= 200, "listDlcs sees 200+ DLC");
            String[] tooMany = new String[1025 * 2];
            for (int i = 0; i < 1025; i++) {
                tooMany[i * 2] = String.format("addcont/PCSE00787/X%04d/data/x.cpk", i);
                tooMany[i * 2 + 1] = "x";
            }
            expectFail(store, zip(tooMany), ">1024 DLC refused");
            check("D199".equals(read(new File(fs, "addcont0/DLC199/data/x.cpk"))),
                    ">1024 refusal leaves installed DLC intact");
        }

        /* v131 (log importer128: ratusan DLC di launcher, game hanya melihat
         * 4 dari PKG, EVD* not installed): id DLC huruf kecil dinormalisasi
         * ke huruf besar supaya folder cocok dengan id yang diminta game;
         * folder lama beda case diganti di tempat, bukan duplikat. */
        {
            new File(fs, "addcont0/evdaar0000000001/data").mkdirs();
            try (FileOutputStream o = new FileOutputStream(
                    new File(fs, "addcont0/evdaar0000000001/data/x.cpk"))) {
                o.write("OLD".getBytes(StandardCharsets.UTF_8));
            }
            r = store.importZip(new ByteArrayInputStream(zip(
                    "addcont/PCSE00787/evdaar0000000001/data/x.cpk", "NEW",
                    "addcont/PCSE00787/EvdAbo0000000002/data/y.cpk", "Y")));
            check(r.dlcIds.contains("EVDAAR0000000001") && r.dlcIds.contains("EVDABO0000000002"),
                    "v131 dlc ids normalized uppercase: " + r.dlcIds);
            check("NEW".equals(read(new File(fs, "addcont0/evdaar0000000001/data/x.cpk"))),
                    "v131 old lowercase folder replaced in place");
            check(!new File(fs, "addcont0/EVDAAR0000000001").exists(),
                    "v131 no duplicate uppercase folder beside the old one");
            check("Y".equals(read(new File(fs, "addcont0/EVDABO0000000002/data/y.cpk"))),
                    "v131 mixed-case id installed uppercase");
        }

        /* v131 layout tambahan: wrapper/ux0/..., rePatch/<title>/...,
         * <title>/addcont/<id>/... (dulu mendarat sebagai lapisan update
         * sampah / tidak terbaca game). */
        {
            r = store.importZip(new ByteArrayInputStream(zip(
                    "PaketDLC/ux0/addcont/PCSE00787/EVDXCH0000000003/data/z.cpk", "Z",
                    "PaketDLC/ux0/patch/PCSE00787/tpk/Chunk07.tpk", "CHUNK07")));
            check("Z".equals(read(new File(fs, "addcont0/EVDXCH0000000003/data/z.cpk"))),
                    "v131 wrapper/ux0/addcont installed as DLC");
            check("CHUNK07".equals(read(new File(fs, "repatch/00-update/tpk/Chunk07.tpk"))),
                    "v131 wrapper/ux0/patch installed as update layer");
            r = store.importZip(new ByteArrayInputStream(zipBytes(
                    "rePatch/PCSE00787/tpk/Chunk08.tpk", "CHUNK08",
                    "rePatch/PCSE00787/tpk/Chunk08.bin", chunkBin(),
                    "rePatch/PCSE00787/Fnames/filename.bin", filenameBin(8))));
            check("CHUNK08".equals(read(new File(fs, "repatch/00-update/tpk/Chunk08.tpk"))),
                    "v131 rePatch/<title> is the update layer");
            check(!new File(fs, "repatch/00-update/rePatch").exists(),
                    "v131 rePatch prefix not nested inside the layer");
            r = store.importZip(new ByteArrayInputStream(zip(
                    "PCSE00787/addcont/EVDXHR0000000004/data/w.cpk", "W")));
            check("W".equals(read(new File(fs, "addcont0/EVDXHR0000000004/data/w.cpk"))),
                    "v131 <title>/addcont/<id> installed as DLC");
        }

        /* v164 (log HP 2026-12-20 06:56): zip patch terenkripsi PFS tidak
         * boleh terpasang mentah. Fixture PFS sintetis (klicensee
         * 00112233...eeff, dibuat dengan vitadecrypt pfs.py builder):
         * Fnames/filename.bin + tpk/Chunk22.{bin,tpk} + data/a.cpk
         * terenkripsi, eboot.bin kode. Tanpa work.bin -> EncryptedPfs,
         * lapisan lama utuh; work.bin salah -> ditolak; work.bin benar
         * -> terdekripsi, sce_pfs/eboot tidak ikut, filename sah. */
        {
            byte[] before = Files.readAllBytes(new File(fs, "repatch/00-update/tpk/Chunk08.tpk").toPath());
            byte[] pfsZip = zipBytes(
                    "patch/PCSE00787/sce_pfs/files.db", gunzipB64(
                        "H4sIAKAaJ2sC/wt2dvVzD3ALZmFgYGAEYgYgg4sBAirCTIT+QwFIHBkc/f328xOlNhWJ3VttbX9ESn0QuM7W86GT6+1U3t0TNx4J+mbm3ty8e3kJwygYBaNg0AJQ3gblew4kMbe8xNzUYsrMBZmZlpmTCjJKLykzjxKzSgqyKfYnMxA7Z5TmZRsZUeQcZHModVdKYkkipf5iA+JEvWQqhBADQ2pSfn4JpZFFJQCuixoQfCaomAxSPCDLw+ovBSifFcrnQAonZPXsUHlOKJ8DTT24zkPLJ8Mx/wMAcArxDAAIAAA="),
                    "patch/PCSE00787/sce_pfs/unicv.db", gunzipB64(
                        "H4sIAKAaJ2sC/wt2dvUM8ndxYmIAAhYGhv9QwKDBMApGwSgY5iAYmP/dQpx8GKH53whIgdkNo2EzCkbBcAc/mBkYRGB5HgjmTxf33yDe/HnrGxcXnWm+sYtYix6NhtIoGAWj9f8oGAWjYHjX/92nFtVqCAj80/OdERa6wfVn96s3G0ZDaRSMgtH6fxSMglEwvOv/x2djTG57B9knaUjt3Pnh6PdmnY2Jo6E0CkbBaP0/CkbBKBje9f/aK1zSPUyzd0wtczHvFtngkuHXFj4aSqNgFIzW/6NgFIyC4V3/n9lX3VC7m6ltobHSDCn23zc0216vGg2lUTAKhicAAP5KPDoALAAA"),
                    "patch/PCSE00787/Fnames/filename.bin",
                        java.util.Base64.getDecoder().decode("d7tFZhbZCYFncLusCaLrUlB8Ly2ZVsoa4YlMwA=="),
                    "patch/PCSE00787/tpk/Chunk22.bin",
                        java.util.Base64.getDecoder().decode("6vTGTR923to/H7CrrJ9jSY7fzOS9Y+7ucsP1FeaNvs4="),
                    "patch/PCSE00787/tpk/Chunk22.tpk",
                        java.util.Base64.getDecoder().decode("gf0ltZYbypk="),
                    "patch/PCSE00787/data/a.cpk",
                        java.util.Base64.getDecoder().decode("eVIUiSxtThMS"),
                    "patch/PCSE00787/eboot.bin",
                        java.util.Base64.getDecoder().decode("VCZ571smem8="));
            try {
                store.importZip(new ByteArrayInputStream(pfsZip));
                check(false, "v164 PFS zip without work.bin refused");
            } catch (AddonZipStore.EncryptedPfsException e) {
                check(true, "v164 PFS zip without work.bin refused (EncryptedPfs)");
            }
            check(java.util.Arrays.equals(before,
                    Files.readAllBytes(new File(fs, "repatch/00-update/tpk/Chunk08.tpk").toPath())),
                    "v164 PFS refusal leaves old layer intact");
            byte[] work = new byte[512];
            byte[] cid = "UP1023-PCSE00787_00-0000000000000000".getBytes(StandardCharsets.UTF_8);
            System.arraycopy(cid, 0, work, 16, cid.length);
            byte[] wrongWork = work.clone();
            try {
                store.importZip(new ByteArrayInputStream(pfsZip), wrongWork);
                check(false, "v164 PFS zip with wrong work.bin refused");
            } catch (IOException e) {
                check(!(e instanceof AddonZipStore.EncryptedPfsException),
                        "v164 PFS zip with wrong work.bin refused: " + e.getMessage());
            }
            check(java.util.Arrays.equals(before,
                    Files.readAllBytes(new File(fs, "repatch/00-update/tpk/Chunk08.tpk").toPath())),
                    "v164 wrong work.bin leaves old layer intact");
            for (int i = 0; i < 16; i++) work[80 + i] = (byte) (i * 0x11);
            r = store.importZip(new ByteArrayInputStream(pfsZip), work);
            check(r.decryptedPfsTrees == 1, "v164 PFS tree decrypted, got " + r.decryptedPfsTrees);
            check("PATCHDATA".equals(read(new File(fs, "repatch/00-update/data/a.cpk"))),
                    "v164 decrypted data file installed");
            check("TPKDATA!".equals(read(new File(fs, "repatch/00-update/tpk/Chunk22.tpk"))),
                    "v164 decrypted Chunk22.tpk installed");
            check(!new File(fs, "repatch/00-update/sce_pfs").exists(), "v164 sce_pfs not installed");
            check(!new File(fs, "repatch/00-update/eboot.bin").exists(), "v164 eboot skipped");
            check(store.installedUpdateProblem() == null, "v164 decrypted layer validates clean");

            /* filename.bin rusak/terenkripsi polos (tanpa sce_pfs) juga
             * ditolak sebelum aktif; lapisan sehat di atas tetap utuh. */
            expectFail(store, zipBytes(
                    "patch/PCSE00787/Fnames/filename.bin", new byte[64],
                    "patch/PCSE00787/data/a.cpk", "X"),
                    "v164 malformed filename.bin refused");
            expectFail(store, zipBytes(
                    "patch/PCSE00787/Fnames/filename.bin", filenameBin(23),
                    "patch/PCSE00787/data/a.cpk", "X"),
                    "v164 filename.bin referencing missing Chunk23 refused");
            check("PATCHDATA".equals(read(new File(fs, "repatch/00-update/data/a.cpk"))),
                    "v164 validation refusal leaves old layer intact");

            /* lapisan lama yang sudah terlanjur PFS mentah terdeteksi
             * untuk auto-OFF di launcher (rollback ke base). */
            new File(fs, "repatch/00-update/sce_pfs").mkdirs();
            try (FileOutputStream o = new FileOutputStream(
                    new File(fs, "repatch/00-update/sce_pfs/files.db"))) {
                o.write("SCENGPFS".getBytes(StandardCharsets.UTF_8));
            }
            check(store.installedUpdateProblem() != null,
                    "v164 installed raw-PFS layer detected: " + store.installedUpdateProblem());
            ModStore.deleteTree(new File(fs, "repatch/00-update/sce_pfs"));
            check(store.installedUpdateProblem() == null, "v164 clean layer no problem");
        }

        if (failed > 0) { System.out.println(failed + "/" + checks + " checks FAILED"); System.exit(1); }
        System.out.println("AddonZipStoreTest: all " + checks + " checks passed");
    }
}
