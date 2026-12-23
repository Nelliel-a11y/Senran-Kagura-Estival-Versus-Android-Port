/* Senran v120: host test FreeBattleStore (overlay Free Battle).
 * javac -d /tmp/fbtest src/org/projectnativ/app/FreeBattleStore.java \
 *   host/org/projectnativ/app/FreeBattleStoreTest.java
 * java -cp /tmp/fbtest org.projectnativ.app.FreeBattleStoreTest
 * Data sintetis mengikuti format terbukti (arcade.bin 175 misi,
 * placement CAT leaf0); tidak ada data game di test ini. */
package org.projectnativ.app;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;

public final class FreeBattleStoreTest {
    static int checks, failed;
    static void check(boolean c, String what) {
        checks++;
        if (!c) { failed++; System.out.println("FAIL " + what); }
    }
    static void wr32(byte[] b, int off, int v) {
        b[off] = (byte) v; b[off + 1] = (byte) (v >>> 8);
        b[off + 2] = (byte) (v >>> 16); b[off + 3] = (byte) (v >>> 24);
    }
    static void wr16(byte[] b, int off, int v) {
        b[off] = (byte) v; b[off + 1] = (byte) (v >>> 8);
    }
    static void write(File f, byte[] data) throws IOException {
        f.getParentFile().mkdirs();
        try (FileOutputStream o = new FileOutputStream(f)) { o.write(data); }
    }

    /* arcade.bin sintetis: 175 misi, 1 unit 92 byte per misi */
    static byte[] syntheticArcade() {
        int recs = 4 + 175 * 24;
        byte[] d = new byte[recs + 175 * 92 + 8 + 8];
        wr32(d, 0, 175);
        for (int i = 0; i < 175; i++) {
            int rec = 4 + i * 24;
            int unit = recs + i * 92;
            wr32(d, rec, unit);
            wr32(d, rec + 4, recs + 175 * 92);
            wr32(d, rec + 8, recs + 175 * 92 + 8);
            wr32(d, rec + 12, 1); wr32(d, rec + 16, 1); wr32(d, rec + 20, 1);
            wr16(d, unit, i);
            wr16(d, unit + 2, i / 5);
            wr16(d, unit + 4, i % 5);
            wr16(d, unit + 16, 5);            /* stage lama bg5 */
            wr16(d, unit + 32, Math.min(i / 5, 26));
        }
        return d;
    }

    /* placement sintetis: CAT 5 leaf, leaf0 3 record (255, boss 10, 255) */
    static byte[] syntheticPlacement(int boss) {
        int leaf0Size = 64 + 16 + 3 * 128;
        byte[] d = new byte[32 + 64 + leaf0Size + 4 * 96];
        wr32(d, 0, 1); wr32(d, 4, 1);          /* root typed, 1 anak */
        wr32(d, 12, 32); wr32(d, 16, d.length - 32);
        wr32(d, 32, 0); wr32(d, 36, 5);        /* node plain, 5 leaf */
        int[] offs = {64, 64 + leaf0Size, 64 + leaf0Size + 96,
                      64 + leaf0Size + 192, 64 + leaf0Size + 288};
        int[] sizes = {leaf0Size, 96, 96, 96, 96};
        for (int i = 0; i < 5; i++) {
            wr32(d, 52 + i * 4, offs[i]);
            wr32(d, 72 + i * 4, sizes[i]);
        }
        int leaf = 32 + 64 + 64;
        wr32(d, leaf, 0); wr32(d, leaf + 4, 5); wr32(d, leaf + 8, 2);
        wr32(d, leaf + 12, 3);
        int leaf1 = 32 + offs[1] + 64;   /* v147 fixture: header leaf1 zako [0,5,2,0] */
        wr32(d, leaf1, 0); wr32(d, leaf1 + 4, 5); wr32(d, leaf1 + 8, 2); wr32(d, leaf1 + 12, 0);
        int[] ids = {255, boss, 255};
        for (int i = 0; i < 3; i++) {
            int rec = leaf + 16 + i * 128;
            wr16(d, rec + 40, ids[i]);
            wr16(d, rec + 48, ids[i]);
        }
        return d;
    }

    static File syntheticFs() throws IOException {
        File fs = Files.createTempDirectory("freebattle-test").toFile();
        byte[] arcade = syntheticArcade();
        byte[] placement = syntheticPlacement(10);
        /* Chunk00.tpk = arcade lalu placement; Chunk00.bin tabelnya */
        byte[] tpk = new byte[arcade.length + placement.length];
        System.arraycopy(arcade, 0, tpk, 0, arcade.length);
        System.arraycopy(placement, 0, tpk, arcade.length, placement.length);
        byte[] chunkBin = new byte[16 + 2 * 16];
        wr32(chunkBin, 8, 2);
        wr32(chunkBin, 16, arcade.length); wr32(chunkBin, 24, 0);
        wr32(chunkBin, 32, placement.length); wr32(chunkBin, 40, arcade.length);
        /* filename.bin: 2 entri (arcade indeks 0, placement indeks 1, chunk 0) */
        String[] names = {"Binary/Mission/arcade.bin", "Placement/pl05/ac000.cat"};
        int namesAt = 8 + 2 * 8;
        int total = namesAt;
        for (String n : names) total += n.getBytes(StandardCharsets.UTF_8).length + 1;
        byte[] fnames = new byte[total];
        wr32(fnames, 0, 0x00060001); wr32(fnames, 4, 2);
        int at = namesAt;
        for (int i = 0; i < 2; i++) {
            byte[] nb = names[i].getBytes(StandardCharsets.UTF_8);
            wr32(fnames, 8 + i * 8, at);
            wr32(fnames, 8 + i * 8 + 4, (i << 16) | 0xff);
            System.arraycopy(nb, 0, fnames, at, nb.length);
            at += nb.length + 1;
        }
        write(new File(fs, "app0/Fnames/filename.bin"), fnames);
        write(new File(fs, "app0/tpk/Chunk00.bin"), chunkBin);
        write(new File(fs, "app0/tpk/Chunk00.tpk"), tpk);
        return fs;
    }

    public static void main(String[] args) throws Exception {
        File fs = syntheticFs();
        byte[] tpkBefore = Files.readAllBytes(new File(fs, "app0/tpk/Chunk00.tpk").toPath());
        FreeBattleStore store = new FreeBattleStore(fs);
        check(!store.current().present, "awal: belum ada overlay");

        /* Ikaruga (1) vs Miyabi (15) di bg12 */
        FreeBattleStore.Result r = store.apply(1, 15, 12);
        check(r.mission == 25 && r.oldEnemy == 10 && r.oldStage == 5,
              "result arena/boss lama/stage lama: " + r.logLine());
        System.out.println(r.logLine());
        FreeBattleStore.Config c = store.current();
        check(c.present && c.enabled && c.player == 1 && c.enemy == 15 && c.stage == 12,
              "current sesudah apply");
        File mod = new File(fs, "repatch/005-freebattle");
        byte[] arcade = Files.readAllBytes(new File(mod, "Binary/Mission/arcade.bin").toPath());
        byte[] placement = Files.readAllBytes(new File(mod, "Placement/pl05/ac000.cat").toPath());
        check(arcade.length == syntheticArcade().length, "arcade overlay ukuran sama");
        int unit = 4 + 175 * 24 + 25 * 92;
        check(FreeBattleStore.rd16s(arcade, unit + 16) == 12, "stage terpatch bg12");
        check(FreeBattleStore.rd16s(arcade, unit + 32) == 1, "pemain terpatch Ikaruga di arena Homura");
        int bossRec = 32 + 64 + 64 + 16 + 128;
        check(FreeBattleStore.rd16s(placement, bossRec + 40) == 15
              && FreeBattleStore.rd16s(placement, bossRec + 48) == 15, "boss terpatch Miyabi");
        check(Arrays.equals(tpkBefore,
              Files.readAllBytes(new File(fs, "app0/tpk/Chunk00.tpk").toPath())),
              "app0 asli tidak berubah");

        /* ganti pilihan: overlay lama terganti, bukan menumpuk */
        store.apply(1, 0, 0);
        c = store.current();
        check(c.enemy == 0 && c.stage == 0, "apply kedua mengganti pilihan");

        /* pilihan tidak sah ditolak dan overlay lama utuh */
        for (int[] bad : new int[][]{{25, 0, 0}, {0, 25, 0}, {0, 0, 18}, {0, 0, 99}, {-1, 0, 0}}) {
            try {
                store.apply(bad[0], bad[1], bad[2]);
                check(false, "pilihan tidak sah diterima " + Arrays.toString(bad));
            } catch (IOException e) {
                check(true, "pilihan tidak sah ditolak " + Arrays.toString(bad));
            }
        }
        c = store.current();
        check(c.present && c.enabled && c.enemy == 0, "overlay lama utuh sesudah penolakan");

        /* v172 Sayuri pl27: nama bounds-safe, picker mapping,
         * apply pemain/musuh Sayuri, pl25/26/28 tetap ditolak */
        check("Sayuri".equals(FreeBattleStore.charName(27))
              && "Ikaruga".equals(FreeBattleStore.charName(1))
              && "pl99".equals(FreeBattleStore.charName(99))
              && "pl-1".equals(FreeBattleStore.charName(-1)),
              "v172 charName Sayuri + bounds");
        check(FreeBattleStore.pickerIndexForChar(27) == 25
              && FreeBattleStore.charForPickerIndex(25) == 27
              && FreeBattleStore.pickerIndexForChar(1) == 1
              && FreeBattleStore.charForPickerIndex(1) == 1
              && FreeBattleStore.pickerIndexForChar(25) == -1
              && FreeBattleStore.charForPickerIndex(26) == -1
              && FreeBattleStore.charOk(27) && !FreeBattleStore.charOk(25)
              && !FreeBattleStore.charOk(26) && !FreeBattleStore.charOk(28),
              "v172 picker Sayuri bukan pl25");
        FreeBattleStore.Result rSayuri = store.apply(1, 27, 23);
        check(rSayuri.logLine().contains("enemy=Sayuri (pl27"),
              "v172 apply Ikaruga vs Sayuri: " + rSayuri.logLine());
        c = store.current();
        check(c.player == 1 && c.enemy == 27 && c.stage == 23,
              "v172 current Sayuri musuh terbaca");
        placement = Files.readAllBytes(new File(mod, "Placement/pl05/ac000.cat").toPath());
        check(FreeBattleStore.rd16s(placement, bossRec + 40) == 27,
              "v172 boss placement terpatch pl27");
        store.apply(27, 1, 23);
        c = store.current();
        check(c.player == 27 && c.enemy == 1, "v172 Sayuri pemain terbaca");
        for (int[] bad : new int[][]{{25, 1, 23}, {1, 26, 23}, {1, 28, 23}}) {
            try {
                store.apply(bad[0], bad[1], bad[2]);
                check(false, "v172 roster ditahan diterima " + Arrays.toString(bad));
            } catch (IOException e) {
                check(true, "v172 roster ditahan ditolak " + Arrays.toString(bad));
            }
        }
        store.apply(1, 15, 12);

        /* matikan / hapus */
        store.disable();
        check(store.current().present && !store.current().enabled, "disable = .off");
        store.apply(1, 15, 12);
        check(store.current().enabled, "apply lagi menyalakan");
        store.clear();
        check(!store.current().present && !mod.exists(), "clear menghapus overlay");

        /* isolasi save */
        check(!store.backupSave(), "backup tanpa savedata0 = false");
        write(new File(fs, "savedata0/savedata.dat"), "SAVE-A".getBytes(StandardCharsets.UTF_8));
        check(store.backupSave() && store.hasSaveBackup(), "backup save");
        try {
            store.backupSave();
            check(false, "backup kedua harus ditolak");
        } catch (IOException e) { check(true, "backup kedua ditolak"); }
        write(new File(fs, "savedata0/savedata.dat"), "SAVE-B".getBytes(StandardCharsets.UTF_8));
        store.restoreSave();
        check("SAVE-A".equals(new String(
              Files.readAllBytes(new File(fs, "savedata0/savedata.dat").toPath()),
              StandardCharsets.UTF_8)), "restore save kembali ke A");
        check(!store.hasSaveBackup(), "backup terbuang sesudah restore");
        check("SAVE-B".equals(new String(Files.readAllBytes(
              new File(fs, "freebattle-save-before-restore/savedata.dat").toPath()),
              StandardCharsets.UTF_8)), "v132 salinan pengaman = save sebelum restore");

        /* v132: dotfile .slotN ikut backup; backup lama tanpa dotfile
         * dilengkapi dari save sekarang; backup kosong ditolak */
        write(new File(fs, "savedata0/.slot4"), "SLOT4".getBytes(StandardCharsets.UTF_8));
        write(new File(fs, "savedata0/savedata004.dat"), "DAT-A".getBytes(StandardCharsets.UTF_8));
        check(store.backupSave(), "v132 backup dengan dotfile");
        check(new File(fs, "freebattle-save-backup/.slot4").isFile(),
              "v132 .slot4 ada di backup");
        String sig1 = store.backupSignature();
        check(!sig1.isEmpty() && sig1.equals(store.backupSignature()),
              "v132 signature stabil untuk backup yang sama");
        /* simulasikan backup native lama: .slot4 hilang dari backup */
        check(new File(fs, "freebattle-save-backup/.slot4").delete(), "v132 hapus .slot4 dari backup");
        write(new File(fs, "savedata0/savedata004.dat"), "DAT-B".getBytes(StandardCharsets.UTF_8));
        store.restoreSave();
        check("DAT-A".equals(new String(Files.readAllBytes(
              new File(fs, "savedata0/savedata004.dat").toPath()), StandardCharsets.UTF_8)),
              "v132 restore backup tanpa dotfile: dat kembali");
        check(new File(fs, "savedata0/.slot4").isFile(),
              "v132 restore backup tanpa dotfile: .slot4 dipertahankan (save tidak hilang)");
        /* backup kosong: restore ditolak, save sekarang utuh */
        new File(fs, "freebattle-save-backup").mkdirs();
        try {
            store.restoreSave();
            check(false, "v132 restore backup kosong harus ditolak");
        } catch (IOException e) { check(true, "v132 restore backup kosong ditolak"); }
        check("DAT-A".equals(new String(Files.readAllBytes(
              new File(fs, "savedata0/savedata004.dat").toPath()), StandardCharsets.UTF_8)),
              "v132 save sekarang utuh sesudah restore kosong ditolak");
        /* arsip backup lama (default pertahankan save sekarang) */
        check(store.archiveSaveBackup() && !store.hasSaveBackup()
              && new File(fs, "freebattle-save-backup-prev").isDirectory(),
              "v132 arsip backup lama ke -prev");
        check(!store.archiveSaveBackup(), "v132 arsip tanpa backup = false");

        /* v170: 00-update tidak pernah dipakai ekstraksi -- arcade
         * longgar patch (stage lama bg7) + filename.bin patch rusak
         * diabaikan, apply tetap dari Chunk base (stage lama bg5) */
        byte[] updArcade = syntheticArcade();
        wr16(updArcade, 4 + 175 * 24 + 25 * 92 + 16, 7);
        write(new File(fs, "repatch/00-update/Binary/Mission/arcade.bin"), updArcade);
        write(new File(fs, "repatch/00-update/Fnames/filename.bin"),
              "GARBAGE!".getBytes(StandardCharsets.UTF_8));
        FreeBattleStore.Result r170 = store.apply(1, 15, 12);
        check(r170.oldStage == 5 && r170.arcadeBytes == syntheticArcade().length,
              "v170 ekstraksi base, 00-update diabaikan: " + r170.logLine());

        /* Save terbaru (shortcut/Free Battle): sumber savedata0,
         * backup lama diabaikan, latestSaveInfo nol tulis. */
        {
            write(new File(fs, "savedata0/costume.dat"),
                  "COSTUME-NEW".getBytes(StandardCharsets.UTF_8));
            write(new File(fs, "freebattle-save-backup/savedata.dat"),
                  "SAVE-OLD".getBytes(StandardCharsets.UTF_8));
            byte[] before = Files.readAllBytes(
                    new File(fs, "savedata0/savedata004.dat").toPath());
            FreeBattleStore.SaveInfo info = store.latestSaveInfo();
            check(info.present && info.files >= 3 && info.bytes > 0
                  && info.newestMtimeMs > 0 && info.backupPresent,
                  "save terbaru: info savedata0 + backup lama terdeteksi tapi diabaikan");
            check(info.logLine("launcher-shortcut").contains("source=fs/savedata0")
                  && info.logLine("launcher-shortcut").contains("backup-used-as-source=0")
                  && info.logLine("launcher-shortcut").contains("restore=0 prompt=0"),
                  "save terbaru: log sumber tanpa isi save");
            check(Arrays.equals(before, Files.readAllBytes(
                    new File(fs, "savedata0/savedata004.dat").toPath()))
                  && "COSTUME-NEW".equals(new String(Files.readAllBytes(
                    new File(fs, "savedata0/costume.dat").toPath()),
                    StandardCharsets.UTF_8)),
                  "save terbaru: latestSaveInfo tidak mengubah save/kostum dressing");
            check("SAVE-OLD".equals(new String(Files.readAllBytes(
                    new File(fs, "freebattle-save-backup/savedata.dat").toPath()),
                    StandardCharsets.UTF_8)),
                  "save terbaru: backup lama tidak disentuh/dipakai");
        }

        /* v182 pemilih slot save: .slotN param 0x34c
         * (title+0x4, subTitle+0x44, modifiedTime+0x30c u16),
         * default terbaru, marker kosong fallback mtime,
         * nama/id invalid diabaikan, nol tulis. */
        {
            new File(fs, "savedata0/.slot4").setLastModified(1_000_000L);
            write(new File(fs, "savedata0/.slot1"),
                  slotParam("Senran Kagura", "Chapter 1",
                            2026, 12, 19, 10, 30, 5));
            write(new File(fs, "savedata0/.slot2"),
                  slotParam("Senran Kagura", "Chapter 9",
                            2026, 12, 20, 13, 50, 53));
            write(new File(fs, "savedata0/savedata001.dat"), new byte[] {1});
            write(new File(fs, "savedata0/savedata002.dat"), new byte[] {2});
            write(new File(fs, "savedata0/savedata009.dat"), new byte[] {9});
            write(new File(fs, "savedata0/.slot9"), new byte[0]);
            new File(fs, "savedata0/.slot9").setLastModified(2_000_000L);
            write(new File(fs, "savedata0/.slot300"),
                  slotParam("Invalid", "", 2027, 1, 1, 0, 0, 0));
            write(new File(fs, "savedata0/.slotx"),
                  slotParam("Invalid", "", 2027, 1, 1, 0, 0, 0));
            java.util.List<FreeBattleStore.SaveSlot> slots =
                    store.saveSlots();
            check(slots.size() == 4 && slots.get(0).id == 2
                  && slots.get(1).id == 1,
                  "v182 slot save urut terbaru dulu, invalid diabaikan: "
                  + slots.size());
            check(store.defaultSaveSlotId() == 2,
                  "v182 default slot save = terbaru (slot 2)");
            check("2026-12-20 13:50:53".equals(slots.get(0).dateLabel)
                  && slots.get(0).label().contains("Slot 2")
                  && slots.get(0).label().contains("2026-12-20 13:50:53")
                  && slots.get(0).label().contains("Senran Kagura")
                  && slots.get(0).label().contains("Chapter 9"),
                  "v182 label slot+tanggal+title/sub terbaca: "
                  + slots.get(0).label().replace('\n', ' '));
            FreeBattleStore.SaveSlot empty = null;
            for (FreeBattleStore.SaveSlot sl : slots)
                if (sl.id == 9) empty = sl;
            check(empty != null && empty.title.isEmpty()
                  && empty.dateLabel.startsWith("1970-"),
                  "v182 marker kosong: tanggal fallback mtime file");
            /* v185 oracle Nelliel: .slot10 System Save Data
             * termuda (sysdata010.dat) tidak boleh menang atas
             * save game termuda; slot10 loadable termuda tetap
             * harus menang. */
            write(new File(fs, "savedata0/.slot10"),
                  slotParam("System Save Data", "",
                            2026, 12, 20, 14, 40, 21));
            write(new File(fs, "savedata0/sysdata010.dat"), new byte[] {10});
            check(store.defaultSaveSlotId() == 2
                  && store.saveSlots().stream().noneMatch(sl -> sl.id == 10),
                  "v185 slot10 system tersingkir, default save game termuda");
            write(new File(fs, "savedata0/savedata010.dat"), new byte[] {10});
            check(store.defaultSaveSlotId() == 10
                  && store.saveSlots().get(0).id == 10,
                  "v185 slot10 loadable termuda tetap default");
            FreeBattleStore noSave = new FreeBattleStore(
                    new File(fs, "no-such-fs"));
            check(noSave.saveSlots().isEmpty()
                  && noSave.defaultSaveSlotId() == -1,
                  "v182 tanpa save: daftar kosong, default -1 (manual)");
        }

        System.out.println(checks + " checks, " + failed + " failed");
        if (failed > 0) System.exit(1);
    }

    /* Param slot sintetis 0x34c: title+0x4, subTitle+0x44,
     * modifiedTime+0x30c u16 LE y/m/d/h/m/s. */
    private static byte[] slotParam(String title, String sub,
                                    int y, int mo, int d,
                                    int h, int mi, int sec) {
        byte[] p = new byte[0x34c];
        byte[] t = title.getBytes(StandardCharsets.UTF_8);
        System.arraycopy(t, 0, p, 0x4, Math.min(t.length, 63));
        byte[] st = sub.getBytes(StandardCharsets.UTF_8);
        System.arraycopy(st, 0, p, 0x44, Math.min(st.length, 127));
        int[] dt = { y, mo, d, h, mi, sec };
        for (int i = 0; i < dt.length; i++) {
            p[0x30c + i * 2] = (byte) (dt[i] & 0xff);
            p[0x30c + i * 2 + 1] = (byte) ((dt[i] >> 8) & 0xff);
        }
        return p;
    }
}
