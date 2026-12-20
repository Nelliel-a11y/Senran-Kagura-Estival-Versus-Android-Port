/* Senran v120: Free Battle (pilih musuh + stage) sebagai overlay data.
 *
 * Bukti format (PCSE00787 base 1.00, diaudit 2026-12-18 dari data + listing
 * recompiled; jangan ubah offset tanpa bukti baru):
 *  - Binary/Mission/arcade.bin (file id 6560 di Fnames/filename.bin) =
 *    Shinobi Girl's Heart: u32 count=175, lalu 175 record 24 byte
 *    (offUnit, offB, offFlow, nUnit, nB, nFlow). 35 grup x 5 misi;
 *    grup = karakter pemain yang dipaksa. Unit misi 92 byte:
 *    i16@0 id misi, i16@2 grup, i16@4 sub (0..4), i16@16 stage (bg id),
 *    i16@32 karakter pemain. CMissionCtrl::SetData = fn_8107fb14
 *    (battleType 1 = arcade, global id = 57 + indeks), loader file
 *    fn_8107fa94 (id 6558 story, 6560 arcade, 6559 network, 6561 pair,
 *    6562 special). Stage terbukti: getter fn_810808b2 membaca i16@16,
 *    pemanggilnya CGameScene SceneUpdate_LoadAfter (0x811338f4) memuat
 *    Model/Field/bg%02d.cat (file 4197+stage), Binary/Touch/bg%02d_tch.cat
 *    (6418+stage), Placement/bg/bg%03d.cat (6207+stage).
 *  - Musuh boss BUKAN di unit misi: ada di file placement per misi
 *    (fn_8107ab16: global id 57..231 -> file 6032+(id-57) =
 *    Placement/pl<grup>/ac<sub>.cat). Placement = CAT bersarang 5 leaf;
 *    leaf0 record 128 byte (header leaf 16 byte: 0,5,2,count): i16@40 =
 *    id karakter musuh (0..24, 255 = spawn pemain), i16@48 = salinannya.
 *    Misi 1 tiap karakter (sub 0) punya tepat 1 record boss untuk semua
 *    25 karakter base (diverifikasi dari data), jadi itu arenanya.
 *  - Urutan nama karakter dari tabel teks game (Shinobi Girl's Heart -
 *    Asuka, Ikaruga, ...; pl01=Ikaruga juga terbukti dari mod pipeline).
 *  - Stage yang ditawarkan hanya yang benar-benar dipakai misi
 *    (0..17, 21..26 dari semua Mission/*.bin); bg18..20 ada filenya tapi
 *    tidak pernah dipakai misi, jadi tidak ditawarkan.
 *
 * Cara kerja: ekstrak arcade.bin + placement arena dari data impor
 * pengguna sendiri (selalu entri Chunk base di app0, v170: lapisan
 * 00-update tidak pernah dipakai, tabel patch tidak koheren dengan
 * eboot base), patch 3 field i16 di atas (ukuran file sama
 * persis, jalur overlay in-place v118), tulis sebagai mod repatch
 * 005-freebattle (menang atas mod pengguna 010+ dan 00-update).
 * app0 asli tidak pernah ditulis; matikan = penanda .off, hapus =
 * folder dibuang, game kembali persis seperti semula. Berlaku mulai
 * Main berikutnya (runtime memindai repatch sekali per proses).
 * Aktivasi terlihat di log sesi: baris "repatch chunk: Binary/Mission/
 * arcade.bin from mod \"005-freebattle\" overlays ..." + "overlaying ..."
 * saat pertama dibaca, sama seperti mod chunk lain.
 *
 * Save/reward: menyelesaikan arena tetap dihitung game sebagai misi
 * Girl's Heart karakter itu (clear/rank/zeni/exp/unlock flow ikut
 * tercatat; tidak ada hook reward yang terbukti aman untuk dimatikan).
 * Save terbaru selalu dipakai (2026-12-20): backup isolasi hanya
 * salinan pengaman sekali-buat, tidak pernah dipulihkan/di-rollback
 * oleh UI dan tidak ada prompt restore. restoreSave()/arsip tetap
 * ada sebagai API host-test/pemulihan manual di luar UI launcher.
 *
 * Kelas ini murni Java (tanpa Android) supaya bisa diuji di host:
 * android-importer/host/org/projectnativ/app/FreeBattleStoreTest.java. */
package org.projectnativ.app;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;

public final class FreeBattleStore {
    public static final String MOD_FOLDER = "005-freebattle";
    public static final String[] CHAR_NAMES = {
        "Asuka", "Ikaruga", "Katsuragi", "Yagyu", "Hibari",
        "Homura", "Yomi", "Hikage", "Mirai", "Haruka",
        "Yumi", "Murakumo", "Yozakura", "Shiki", "Minori",
        "Miyabi", "Murasaki", "Imu", "Ryobi", "Ryona",
        "Jasmine", "Ryoki", "Renka", "Hanabi", "Kafuru",
    };
    /* v172: Sayuri pl27 (roster eksperimen v171, panel in-game)
     * ditulis ke freebattle.json oleh UI native; CHAR_NAMES[27]
     * di launcher crash sesudahnya.  Nama/picker lewat helper
     * bounds-safe ini; pl25/26/28+ tetap ditolak (Chunk16). */
    public static final int SAYURI_ID = 27;
    public static boolean charOk(int id) {
        return (id >= 0 && id < CHAR_NAMES.length) || id == SAYURI_ID;
    }
    public static String charName(int id) {
        if (id >= 0 && id < CHAR_NAMES.length) return CHAR_NAMES[id];
        if (id == SAYURI_ID) return "Sayuri";
        return "pl" + id;
    }
    /* Picker launcher: 25 nama base + Sayuri di akhir; indeks
     * picker 25 memetakan ke pl27, bukan pl25. */
    public static final String[] CHAR_PICKER_NAMES = {
        "Asuka", "Ikaruga", "Katsuragi", "Yagyu", "Hibari",
        "Homura", "Yomi", "Hikage", "Mirai", "Haruka",
        "Yumi", "Murakumo", "Yozakura", "Shiki", "Minori",
        "Miyabi", "Murasaki", "Imu", "Ryobi", "Ryona",
        "Jasmine", "Ryoki", "Renka", "Hanabi", "Kafuru",
        "Sayuri",
    };
    public static int pickerIndexForChar(int id) {
        if (id >= 0 && id < CHAR_NAMES.length) return id;
        if (id == SAYURI_ID) return CHAR_PICKER_NAMES.length - 1;
        return -1;
    }
    public static int charForPickerIndex(int index) {
        if (index >= 0 && index < CHAR_NAMES.length) return index;
        if (index == CHAR_PICKER_NAMES.length - 1) return SAYURI_ID;
        return -1;
    }
    /* bg id yang dipakai misi mana pun (story/arcade/pair/special) */
    public static final int[] STAGES = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17,
        21, 22, 23, 24, 25, 26,
    };

    /* v146: nama tempat asli (daftar stage game), Indonesia; kode bg hanya log */
    public static final String[] STAGE_NAMES = { "Tempat Latihan", "Akademi Hanzo (Senja)", "Gimnasium Akademi Hanzo", "Halaman Akademi Hebijo", "Atap Akademi Hebijo", "Dalam Akademi Gessen", "Atap Akademi Gessen", "Area Latihan Gunung Orochi", "Desa Gunung Orochi", "Pertokoan Sensoji", "Halaman Sensoji", "Hutan Requiem", "Area Festival", "Area Festival Salju", "Pantai Tropis (Siang)", "Desa Pemandian Air Panas", "Gerbang Festival Shinobi", "Pusat Kota Malam Hari", null, null, null, "Atap Akademi Hanzo (Senja)", "Pemandian Air Panas", "Akademi Hanzo (Siang)", "Pantai Tropis (Senja)", "Pantai Tropis (Malam)", "Atap Akademi Hanzo (Siang)" };
    public static String stageName(int stage) {
        return stage >= 0 && stage < STAGE_NAMES.length && STAGE_NAMES[stage] != null
                ? STAGE_NAMES[stage] : "Tempat tidak dikenal";
    }
    private final File fs;          /* fs/ (app0, repatch, savedata0 di dalamnya) */
    private final File modDir;      /* fs/repatch/005-freebattle */
    private final File offMarker;   /* fs/repatch/005-freebattle.off */
    private final File backupDir;   /* fs/freebattle-save-backup */

    public FreeBattleStore(File fsDir) {
        this.fs = fsDir;
        this.modDir = new File(fsDir, "repatch/" + MOD_FOLDER);
        this.offMarker = new File(fsDir, "repatch/" + MOD_FOLDER + ".off");
        this.backupDir = new File(fsDir, "freebattle-save-backup");
    }

    public static final class Config {
        public int player = -1, enemy = -1, stage = -1;
        public boolean present;     /* overlay pernah dibuat */
        public boolean enabled;     /* present dan tanpa penanda .off */
    }

    public static final class Result {
        public int player, enemy, stage, mission, oldEnemy, oldStage;
        public String placementPath;
        public int arcadeBytes, placementBytes;
        public String logLine() {
            return "freebattle: player=" + charName(player) + " (pl" + player + ")"
                + " enemy=" + charName(enemy) + " (pl" + enemy + ", was pl" + oldEnemy + ")"
                + " stage=bg" + stage + " (was bg" + oldStage + ")"
                + " arena=arcade mission " + mission + " placement=" + placementPath
                + " overlay=" + MOD_FOLDER + " (" + arcadeBytes + "+" + placementBytes
                + " bytes, same size, applies next Main)";
        }
    }

    /* ---------------- status ---------------- */

    public Config current() {
        Config c = new Config();
        File state = new File(modDir, "freebattle.json");
        c.present = modDir.isDirectory() && state.isFile();
        c.enabled = c.present && !offMarker.isFile();
        if (c.present) {
            try {
                String s = new String(Files.readAllBytes(state.toPath()), StandardCharsets.UTF_8);
                c.player = jsonInt(s, "player");
                c.enemy = jsonInt(s, "enemy");
                c.stage = jsonInt(s, "stage");
            } catch (IOException ignored) { /* present tetap, nilai -1 */ }
        }
        return c;
    }

    private static int jsonInt(String s, String key) {
        int i = s.indexOf("\"" + key + "\"");
        if (i < 0) return -1;
        int j = s.indexOf(':', i);
        if (j < 0) return -1;
        int k = j + 1;
        while (k < s.length() && (s.charAt(k) == ' ' || s.charAt(k) == '\t')) k++;
        int start = k;
        if (k < s.length() && s.charAt(k) == '-') k++;
        while (k < s.length() && Character.isDigit(s.charAt(k))) k++;
        if (k == start) return -1;
        try { return Integer.parseInt(s.substring(start, k)); }
        catch (NumberFormatException e) { return -1; }
    }

    /* ---------------- buat / matikan / hapus overlay ---------------- */

    /* Buat (atau ganti) overlay Free Battle dan nyalakan. Gagal = IOException
     * dan overlay lama utuh (staging + rename, pola ModStore). */
    public Result apply(int player, int enemy, int stage) throws IOException {
        if (!charOk(player))
            throw new IOException("freebattle: player pl" + player + " di luar roster 0..24+Sayuri27");
        if (!charOk(enemy))
            throw new IOException("freebattle: enemy pl" + enemy + " di luar roster 0..24+Sayuri27");
        boolean stageOk = false;
        for (int s : STAGES) if (s == stage) stageOk = true;
        if (!stageOk)
            throw new IOException("freebattle: stage bg" + stage + " tidak dipakai misi mana pun, ditolak");

        int mission = 25;   /* unit25 battle Girl's Heart, sama in-game */
        /* v151: placement arena misi Homura 1 = pl05 (log v145
         * diserve dari 005-freebattle, musuh panel spawn; v150
         * pl<pemain> membuat musuh kembali Asuka bawaan) */
        String placementPath = String.format("Placement/pl%02d/ac000.cat", 5);

        byte[] arcade = extractInternal("Binary/Mission/arcade.bin");
        byte[] placement = extractInternal(placementPath);

        Result r = new Result();
        r.player = player; r.enemy = enemy; r.stage = stage; r.mission = mission;
        r.placementPath = placementPath;
        r.arcadeBytes = arcade.length; r.placementBytes = placement.length;
        r.oldStage = patchArcadeStage(arcade, mission, player, stage);
        r.oldEnemy = patchPlacementBoss(placement, enemy);
        try {   /* v147 spawn Y mengikuti tanah stage pilihan */
            String[] variant = { "Placement/bg/bg001_01.cat", "Placement/bg/bg014_01.cat", "Placement/bg/bg014_02.cat", "Placement/bg/bg021_01.cat" };
            byte[] bg = extractInternal(stage >= 23 && stage <= 26 ? variant[stage - 23]
                    : String.format("Placement/bg/bg%03d.cat", stage));
            float ground = stageGroundY(bg);
            patchSpawnY(placement, ground);
            System.err.println("freebattle spawn: stage bg" + stage + " ground y=" + ground + " (v147)");
        } catch (IOException e) {
            System.err.println("freebattle spawn: ground stage bg" + stage + " tidak terbaca, spawn y asli");
        }

        File repatch = new File(fs, "repatch");
        if (!repatch.isDirectory() && !repatch.mkdirs())
            throw new IOException("freebattle: tidak bisa membuat " + repatch);
        File staging = new File(repatch, ".freebattle-staging");
        deleteTree(staging);
        try {
            writeFile(new File(staging, "Binary/Mission/arcade.bin"), arcade);
            writeFile(new File(staging, placementPath), placement);
            /* v147: overlay stage bg10 v146 dihapus (mati saat spawn); stage via hook SetData RAM */
            writeFile(new File(staging, "mod.json"),
                ("{\"name\":\"Free Battle (otomatis)\",\"version\":\"1\","
                 + "\"description\":\"Overlay Free Battle dari Pengaturan; jangan edit manual.\"}\n")
                    .getBytes(StandardCharsets.UTF_8));
            writeFile(new File(staging, "freebattle.json"),
                ("{\"player\":" + player + ",\"enemy\":" + enemy + ",\"stage\":" + stage
                 + ",\"mission\":" + mission + "}\n").getBytes(StandardCharsets.UTF_8));
            /* tukar atomik: lama -> .freebattle-old, staging -> tujuan */
            File old = new File(repatch, ".freebattle-old");
            deleteTree(old);
            boolean hadOld = modDir.isDirectory();
            if (hadOld && !modDir.renameTo(old))
                throw new IOException("freebattle: tidak bisa memindah overlay lama");
            if (!staging.renameTo(modDir)) {
                if (hadOld) old.renameTo(modDir);   /* rollback */
                throw new IOException("freebattle: tidak bisa memasang overlay");
            }
            deleteTree(old);
        } finally {
            deleteTree(staging);
        }
        if (offMarker.isFile() && !offMarker.delete())
            throw new IOException("freebattle: overlay terpasang tapi penanda .off tidak terhapus");
        return r;
    }

    /* Matikan tanpa menghapus (game kembali asli mulai Main berikutnya). */
    public void disable() throws IOException {
        if (!modDir.isDirectory()) return;
        if (!offMarker.isFile() && !offMarker.createNewFile())
            throw new IOException("freebattle: tidak bisa membuat penanda .off");
    }

    /* Hapus overlay sepenuhnya. */
    public void clear() throws IOException {
        deleteTree(modDir);
        if (offMarker.isFile()) offMarker.delete();
    }


    /* v147 tanah stage dari Placement/bg leaf0 Y terendah + spawn Y */
    static float stageGroundY(byte[] bg) throws IOException {
        if (bg.length < 96 || rd32(bg, 0) != 1)   /* v148: bg @36=4 */
            throw new IOException("placement bg tidak dikenal");
        int off0 = rd32(bg, 52), size0 = rd32(bg, 72);
        int leaf = 32 + off0 + 64;
        if (off0 < 0 || size0 < 80 || leaf + 16 > bg.length || 32 + off0 + size0 > bg.length)
            throw new IOException("leaf0 placement bg di luar file");
        int count = rd32(bg, leaf + 12);
        if (count < 1 || count > 256 || leaf + 16 + count * 128 > bg.length)
            throw new IOException("count placement bg tidak masuk akal");
        float best = Float.MAX_VALUE;
        for (int i = 0; i < count; i++) {
            float y = Float.intBitsToFloat(rd32(bg, leaf + 16 + i * 128 + 4));
            if (!Float.isNaN(y) && y > -1000f && y < best) best = y;
        }
        if (best == Float.MAX_VALUE) throw new IOException("ground tidak ketemu");
        return best;
    }
    static void patchSpawnY(byte[] placement, float groundY) {
        int leaf = 32 + rd32(placement, 52) + 64;
        int count = rd32(placement, leaf + 12);
        int bits = Float.floatToIntBits(groundY + 0.02f);
        for (int i = 0; i < count; i++) {
            int rec = leaf + 16 + i * 128;
            placement[rec + 4] = (byte) bits; placement[rec + 5] = (byte) (bits >>> 8);
            placement[rec + 6] = (byte) (bits >>> 16); placement[rec + 7] = (byte) (bits >>> 24);
        }
    }
    /* Patch stage unit misi; kembalikan stage lama. Semua guard dari data. */
    static int patchArcadeStage(byte[] arcade, int mission, int player, int stage) throws IOException {
        if (arcade.length < 4 + 175 * 24)
            throw new IOException("freebattle: arcade.bin terlalu kecil (" + arcade.length + ")");
        int count = rd32(arcade, 0);
        if (count != 175)
            throw new IOException("freebattle: arcade.bin count " + count + " != 175, bukan data PCSE00787 1.00");
        int rec = 4 + mission * 24;
        int offUnit = rd32(arcade, rec);
        int nUnit = rd32(arcade, rec + 12);
        if (nUnit < 1 || offUnit < 0 || offUnit + 92 > arcade.length)
            throw new IOException("freebattle: record misi " + mission + " tidak masuk akal");
        int id = rd16s(arcade, offUnit);
        int group = rd16s(arcade, offUnit + 2);
        int sub = rd16s(arcade, offUnit + 4);
        int oldStage = rd16s(arcade, offUnit + 16);
        int forcedPlayer = rd16s(arcade, offUnit + 32);
        if (id != mission || group != 5 || sub != 0 || forcedPlayer != 5)
            throw new IOException("freebattle: unit misi " + mission + " tidak cocok"
                + " (id=" + id + " grup=" + group + " sub=" + sub + " pemain=" + forcedPlayer + ")");
        boolean oldOk = false;
        for (int s : STAGES) if (s == oldStage) oldOk = true;
        if (!oldOk)
            throw new IOException("freebattle: stage lama bg" + oldStage + " di luar daftar misi, ditolak");
        wr16(arcade, offUnit + 16, stage);
        wr16(arcade, offUnit + 32, player);   /* v147: pemain pilihan di arena Homura */
        return oldStage;
    }

    /* Patch id boss leaf0 placement; kembalikan id lama. */
    static int patchPlacementBoss(byte[] placement, int enemy) throws IOException {
        if (placement.length < 96)
            throw new IOException("freebattle: placement terlalu kecil (" + placement.length + ")");
        /* root CAT typed 1 anak; node anak di 32: plain, 5 leaf */
        if (rd32(placement, 0) != 1 || rd32(placement, 4) != 1 || rd32(placement, 32) != 0
                || rd32(placement, 36) != 5)
            throw new IOException("freebattle: header placement tidak dikenal");
        int off0 = rd32(placement, 52);
        int size0 = rd32(placement, 72);
        int leaf = 32 + off0 + 64;   /* leaf0 sesudah header CAT bersarangnya */
        if (off0 < 0 || size0 < 64 + 16 || leaf + 16 > placement.length
                || 32 + off0 + size0 > placement.length)
            throw new IOException("freebattle: leaf0 placement di luar file");
        if (rd32(placement, leaf) != 0 || rd32(placement, leaf + 4) != 5
                || rd32(placement, leaf + 8) != 2)
            throw new IOException("freebattle: header leaf0 placement tidak dikenal");
        int count = rd32(placement, leaf + 12);
        if (count < 1 || count > 64 || leaf + 16 + count * 128 > placement.length)
            throw new IOException("freebattle: count leaf0 " + count + " tidak masuk akal");
        int bossRec = -1, bossId = -1;
        for (int i = 0; i < count; i++) {
            int rec = leaf + 16 + i * 128;
            int id = rd16s(placement, rec + 40);
            if (id == 255) continue;              /* spawn pemain */
            if (bossRec >= 0)
                throw new IOException("freebattle: arena punya >1 boss, ditolak");
            if (id < 0 || id >= CHAR_NAMES.length || rd16s(placement, rec + 48) != id)
                throw new IOException("freebattle: record boss id " + id + " tidak dikenal");
            bossRec = rec; bossId = id;
        }
        if (bossRec < 0)
            throw new IOException("freebattle: arena tidak punya record boss");
        wr16(placement, bossRec + 40, enemy);
        wr16(placement, bossRec + 48, enemy);
        /* v142 true 1vs1: leaf1 = record spawn zako/mob (header
         * [0,5,2,N], record 128 byte word@+36==1; pl05 ac000 N=7).
         * Count -> 0, boss+pemain tetap. Cermin freebattle.h. */
        int off1 = rd32(placement, 56), size1 = rd32(placement, 76);
        int leaf1 = 32 + off1 + 64;
        if (off1 < 0 || size1 < 64 + 16 || leaf1 + 16 > placement.length
                || 32 + off1 + size1 > placement.length)
            throw new IOException("freebattle: leaf1 (zako) placement di luar file");
        if (rd32(placement, leaf1) != 0 || rd32(placement, leaf1 + 4) != 5
                || rd32(placement, leaf1 + 8) != 2)
            throw new IOException("freebattle: header leaf1 (zako) tidak dikenal");
        int zako = rd32(placement, leaf1 + 12);
        if (zako < 0 || zako > 256 || leaf1 + 16 + zako * 128 > placement.length)
            throw new IOException("freebattle: count leaf1 (zako) tidak masuk akal");
        for (int i = 0; i < zako; i++)
            if (rd32(placement, leaf1 + 16 + i * 128 + 36) != 1)
                throw new IOException("freebattle: record leaf1 bukan spawn zako, ditolak");
        /* v143: count->0 saja tidak cukup (log importer142 kroco
         * tetap spawn) -- loader menurunkan record dari ukuran leaf
         * (size=96+128*count; leaf count-0 bawaan size=96). Samakan
         * persis leaf count-0: size root->96, sub-header ->64/16,
         * count->0, record dinolkan. Cermin freebattle.h. */
        placement[leaf1 + 12] = placement[leaf1 + 13] = 0;
        placement[leaf1 + 14] = placement[leaf1 + 15] = 0;
        java.util.Arrays.fill(placement, leaf1 + 16, leaf1 + 16 + zako * 128, (byte) 0);
        int sub = 32 + off1;
        placement[76] = 96; placement[77] = placement[78] = placement[79] = 0;
        placement[sub + 16] = 64; placement[sub + 17] = placement[sub + 18] = placement[sub + 19] = 0;
        placement[sub + 56] = 16; placement[sub + 57] = placement[sub + 58] = placement[sub + 59] = 0;
        /* v154: leaf3 TIDAK lagi dinolkan (cermin freebattle.h).
         * Penolkan v151 diduga membunuh spawn musuh jalur direct
         * (log v152/v153: 1 cast pemain saja, nol descriptor);
         * dialog Girl's Heart dibuang flow-skip hook Mulai. */
        int off3 = rd32(placement, 64), size3 = rd32(placement, 84);
        int leaf3 = 32 + off3 + 64;
        if (off3 >= 0 && size3 >= 64 + 16 && leaf3 + 16 <= placement.length
                && 32 + off3 + size3 <= placement.length
                && rd32(placement, leaf3) == 0 && rd32(placement, leaf3 + 4) == 5
                && rd32(placement, leaf3 + 8) == 2) {
            System.err.println("freebattle dialog: " + rd32(placement, leaf3 + 12)
                    + " trigger leaf3 placement dibiarkan utuh (v154)");
        }
        return bossId;
    }

    /* ---------------- save terbaru + isolasi save ----------------
     * Nelliel 2026-12-20: shortcut/Free Battle selalu memakai save
     * TERBARU di fs/savedata0 (termasuk kostum/aksesori/rambut
     * dressing room). Backup lama tidak pernah dipulihkan/di-rollback
     * otomatis dan tidak ada prompt restore yang membuang progres.
     * Backup isolasi hanya salinan pengaman; sumber load selalu
     * savedata0. latestSaveInfo() hanya membaca metadata (tanpa isi
     * save) untuk log bukti sumber, tidak menulis apa pun. */

    public static final class SaveInfo {
        public final boolean present;
        public final int files;
        public final long bytes;
        public final long newestMtimeMs;
        public final boolean backupPresent;
        SaveInfo(boolean present, int files, long bytes, long newestMtimeMs,
                 boolean backupPresent) {
            this.present = present; this.files = files; this.bytes = bytes;
            this.newestMtimeMs = newestMtimeMs; this.backupPresent = backupPresent;
        }
        public String logLine(String where) {
            return "freebattle save-source: " + where
                    + " source=fs/savedata0 present=" + (present ? 1 : 0)
                    + " files=" + files + " bytes=" + bytes
                    + " newest-mtime-ms=" + newestMtimeMs
                    + " backup-present=" + (backupPresent ? 1 : 0)
                    + " backup-used-as-source=0 restore=0 prompt=0"
                    + " (save terbaru dipakai, backup lama diabaikan)";
        }
    }

    public SaveInfo latestSaveInfo() {
        File save = new File(fs, "savedata0");
        long[] acc = { 0, 0, 0 };   /* files, bytes, newest mtime */
        boolean present = save.isDirectory();
        if (present) saveInfoWalk(save, acc);
        return new SaveInfo(present, (int) acc[0], acc[1], acc[2],
                backupDir.isDirectory());
    }
    private static void saveInfoWalk(File f, long[] acc) {
        File[] kids = f.listFiles();
        if (kids == null) return;
        for (File k : kids) {
            if (k.isDirectory()) saveInfoWalk(k, acc);
            else if (k.isFile()) {
                acc[0]++; acc[1] += k.length();
                if (k.lastModified() > acc[2]) acc[2] = k.lastModified();
            }
        }
    }

    /* ---------------- pemilih slot save (v182) ----------------
     * Panel launcher FREE BATTLE menampilkan slot save yang ada
     * (label slot + tanggal terbaca, default terbaru) dan pilihan
     * diteruskan ke native; native menjawab dialog load HANYA
     * baris exists dengan id slot itu. Sumber: marker
     * fs/savedata0/.slotN (N 0..255) berisi SceAppUtilSaveData
     * SlotParam 0x34c byte (apputil.c slot_read): title +0x4
     * (64), subTitle +0x44 (128), detail +0xc4 (512),
     * modifiedTime +0x30c (u16 LE tahun/bulan/tanggal/jam/menit/
     * detik). Marker kosong/param tidak valid: tanggal dari
     * mtime file. Hanya membaca, tidak menulis save apa pun.
     * v185: marker saja tidak cukup -- .slot10 Nelliel adalah
     * System Save Data (sysdata010.dat), sering termuda tetapi
     * tidak ditawarkan dialog load game. Slot hanya masuk
     * daftar bila file data loadable pasangannya
     * savedataNNN.dat ada dan tidak kosong. Slot 10 tidak
     * di-hard-exclude: bila savedata010.dat ada dan tanggalnya
     * termuda, slot 10 tetap default. */
    public static final class SaveSlot {
        public final int id;
        public final String title;
        public final String subTitle;
        public final String detail;
        public final String dateLabel;   /* "yyyy-MM-dd HH:mm:ss" */
        public final long sortKeyMs;     /* untuk urutan terbaru */
        SaveSlot(int id, String title, String subTitle, String detail,
                 String dateLabel, long sortKeyMs) {
            this.id = id; this.title = title; this.subTitle = subTitle;
            this.detail = detail; this.dateLabel = dateLabel;
            this.sortKeyMs = sortKeyMs;
        }
        /* Label besar terbaca di panel/pemilih. */
        public String label() {
            StringBuilder b = new StringBuilder();
            b.append("Slot ").append(id).append(" \u00b7 ").append(dateLabel);
            if (!title.isEmpty()) b.append("\n").append(title);
            if (!subTitle.isEmpty()) {
                if (title.isEmpty()) b.append("\n");
                else b.append(" \u00b7 ");
                b.append(subTitle);
            }
            return b.toString();
        }
    }

    /* Semua slot yang ada, terbaru dulu (tie: id terkecil dulu). */
    public List<SaveSlot> saveSlots() {
        List<SaveSlot> out = new ArrayList<>();
        File save = new File(fs, "savedata0");
        File[] kids = save.isDirectory() ? save.listFiles() : null;
        if (kids != null) {
            for (File k : kids) {
                String name = k.getName();
                if (!k.isFile() || !name.startsWith(".slot")) continue;
                int id;
                try {
                    id = Integer.parseInt(name.substring(5));
                } catch (NumberFormatException e) { continue; }
                if (id < 0 || id >= 256) continue;
                File data = new File(save, String.format(
                        java.util.Locale.US, "savedata%03d.dat", id));
                if (!data.isFile() || data.length() <= 0) continue;
                out.add(readSaveSlot(k, id));
            }
        }
        out.sort((a, b) -> a.sortKeyMs != b.sortKeyMs
                ? Long.compare(b.sortKeyMs, a.sortKeyMs)
                : Integer.compare(a.id, b.id));
        return out;
    }

    /* Slot default panel: yang terbaru, -1 bila tidak ada save. */
    public int defaultSaveSlotId() {
        List<SaveSlot> slots = saveSlots();
        return slots.isEmpty() ? -1 : slots.get(0).id;
    }

    private static SaveSlot readSaveSlot(File marker, int id) {
        byte[] param = new byte[0x34c];
        int read = 0;
        try (FileInputStream in = new FileInputStream(marker)) {
            int n;
            while (read < param.length
                    && (n = in.read(param, read, param.length - read)) > 0)
                read += n;
        } catch (IOException ignored) { /* marker tetap slot, mtime saja */ }
        String title = slotText(param, 0x4, 64);
        String sub = slotText(param, 0x44, 128);
        String detail = slotText(param, 0xc4, 512);
        int y = u16le(param, 0x30c), mo = u16le(param, 0x30e);
        int d = u16le(param, 0x310), h = u16le(param, 0x312);
        int mi = u16le(param, 0x314), sec = u16le(param, 0x316);
        String dateLabel;
        long sortKey;
        if (y >= 2000 && y <= 2100 && mo >= 1 && mo <= 12
                && d >= 1 && d <= 31 && h < 24 && mi < 60 && sec < 60) {
            dateLabel = String.format(java.util.Locale.US,
                    "%04d-%02d-%02d %02d:%02d:%02d", y, mo, d, h, mi, sec);
            java.util.Calendar cal = new java.util.GregorianCalendar(
                    y, mo - 1, d, h, mi, sec);
            cal.set(java.util.Calendar.MILLISECOND, 0);
            sortKey = cal.getTimeInMillis();
        } else {
            long mtime = marker.lastModified();
            dateLabel = new java.text.SimpleDateFormat(
                    "yyyy-MM-dd HH:mm:ss", java.util.Locale.US)
                    .format(new java.util.Date(mtime));
            sortKey = mtime;
        }
        return new SaveSlot(id, title, sub, detail, dateLabel, sortKey);
    }

    private static int u16le(byte[] b, int off) {
        return (b[off] & 0xff) | ((b[off + 1] & 0xff) << 8);
    }

    /* Teks param seperti apputil.c slot_text: UTF-8, atau
     * UTF-16LE bila byte pertama bukan NUL dan byte kedua NUL;
     * berhenti di NUL, baris baru jadi pemisah. */
    private static String slotText(byte[] b, int off, int len) {
        int end = Math.min(b.length, off + len);
        boolean wide = end - off >= 2 && b[off] != 0 && b[off + 1] == 0;
        StringBuilder out = new StringBuilder();
        if (wide) {
            for (int i = off; i + 1 < end; i += 2) {
                int u = u16le(b, i);
                if (u == 0) break;
                out.append((char) u);
            }
        } else {
            int i = off;
            while (i < end && b[i] != 0) i++;
            out.append(new String(b, off, i - off, StandardCharsets.UTF_8));
        }
        return out.toString().replace('\r', ' ').replace('\n', ' ')
                .replaceAll("\\s+", " ").trim();
    }

    public boolean hasSaveBackup() { return backupDir.isDirectory(); }

    /* Tanda tangan backup untuk dialog "sekali saja" di launcher: backup
     * yang sama tidak ditawarkan berulang tiap onResume. Berubah bila
     * backup dibuat ulang (mtime + jumlah/ukuran file). */
    public String backupSignature() {
        if (!backupDir.isDirectory()) return "";
        long[] acc = { backupDir.lastModified(), 0, 0 };
        signatureWalk(backupDir, acc);
        return acc[0] + ":" + acc[1] + ":" + acc[2];
    }
    private static void signatureWalk(File f, long[] acc) {
        File[] kids = f.listFiles();
        if (kids == null) return;
        for (File k : kids) {
            if (k.isDirectory()) signatureWalk(k, acc);
            else { acc[1]++; acc[2] += k.length(); if (k.lastModified() > acc[0]) acc[0] = k.lastModified(); }
        }
    }

    private static boolean hasAnyFile(File dir) {
        File[] kids = dir.listFiles();
        if (kids == null) return false;
        for (File k : kids) if (k.isFile() || (k.isDirectory() && hasAnyFile(k))) return true;
        return false;
    }

    /* Salin fs/savedata0 ke backup (termasuk dotfile .slotN). Menolak
     * menimpa backup yang ada supaya save sebelum sesi Free Battle tidak
     * tertimpa save sesudahnya. Kembalikan false bila tidak ada savedata0
     * atau kosong (backup kosong tidak boleh dibuat: restore-nya akan
     * menghapus save yang ada). */
    public boolean backupSave() throws IOException {
        File save = new File(fs, "savedata0");
        if (!save.isDirectory() || !hasAnyFile(save)) return false;
        if (backupDir.isDirectory())
            throw new IOException("freebattle: backup save sudah ada; pulihkan atau buang dulu");
        File staging = new File(fs, ".freebattle-save-staging");
        deleteTree(staging);
        try {
            copyTree(save, staging);
            if (!hasAnyFile(staging))
                throw new IOException("freebattle: backup save kosong, dibatalkan");
            if (!staging.renameTo(backupDir))
                throw new IOException("freebattle: tidak bisa memasang backup save");
        } finally {
            deleteTree(staging);
        }
        return true;
    }

    /* Arsipkan backup lama ke freebattle-save-backup-prev (satu generasi,
     * tidak pernah ditawarkan dialog) supaya Main berikutnya bisa backup
     * save SEKARANG tanpa dialog dan tanpa membuang backup lama diam-diam.
     * Default = pertahankan save sekarang. */
    public boolean archiveSaveBackup() throws IOException {
        if (!backupDir.isDirectory()) return false;
        File prev = new File(fs, "freebattle-save-backup-prev");
        deleteTree(prev);
        if (!backupDir.renameTo(prev))
            throw new IOException("freebattle: tidak bisa mengarsipkan backup save lama");
        return true;
    }

    /* Kembalikan savedata0 dari backup lalu buang backup. Aman terhadap
     * kehilangan save (v132):
     *  - backup kosong/tanpa file ditolak, save sekarang tidak disentuh;
     *  - backup lama dari jalur native yang kehilangan dotfile .slotN
     *    dilengkapi .slotN dari save sekarang (tanpa itu game menganggap
     *    slot kosong = "save hilang");
     *  - save sekarang disalin dulu ke freebattle-save-before-restore
     *    (satu generasi, tidak ditawarkan dialog) sebelum ditukar;
     *  - tukar via rename dengan rollback, bukan delete-then-rename. */
    public void restoreSave() throws IOException {
        if (!backupDir.isDirectory())
            throw new IOException("freebattle: tidak ada backup save");
        if (!hasAnyFile(backupDir))
            throw new IOException("freebattle: backup save kosong; save sekarang dipertahankan");
        File save = new File(fs, "savedata0");
        File staging = new File(fs, ".freebattle-save-staging");
        File safetyStaging = new File(fs, ".freebattle-save-safety-staging");
        File safety = new File(fs, "freebattle-save-before-restore");
        File trash = new File(fs, ".freebattle-save-trash");
        deleteTree(staging);
        deleteTree(safetyStaging);
        deleteTree(trash);
        try {
            copyTree(backupDir, staging);
            if (save.isDirectory()) {
                /* lengkapi dotfile yang hilang di backup dari save sekarang */
                File[] kids = save.listFiles();
                if (kids != null) for (File k : kids)
                    if (k.isFile() && k.getName().startsWith(".")
                            && !new File(staging, k.getName()).exists())
                        copyTree(k, new File(staging, k.getName()));
                copyTree(save, safetyStaging);
            }
            if (!hasAnyFile(staging))
                throw new IOException("freebattle: hasil restore kosong; save sekarang dipertahankan");
            if (safetyStaging.isDirectory()) {
                deleteTree(safety);
                if (!safetyStaging.renameTo(safety))
                    throw new IOException("freebattle: tidak bisa menyimpan salinan pengaman; restore dibatalkan");
            }
            boolean hadSave = save.isDirectory();
            if (hadSave && !save.renameTo(trash))
                throw new IOException("freebattle: tidak bisa memindah save sekarang; restore dibatalkan");
            if (!staging.renameTo(save)) {
                if (hadSave) trash.renameTo(save);   /* rollback */
                throw new IOException("freebattle: tidak bisa memulihkan save (backup + save sekarang masih ada)");
            }
            deleteTree(trash);
        } finally {
            deleteTree(staging);
            deleteTree(safetyStaging);
        }
        deleteTree(backupDir);
    }

    public void discardSaveBackup() throws IOException { deleteTree(backupDir); }

    /* ---------------- ekstraksi data impor pengguna ---------------- */

    /* v170: ekstraksi SELALU dari base app0, tidak pernah 00-update
     * (cermin freebattle.h). Eboot base v1.00 + repatch table-base:
     * overlay 005 dari arcade/placement patch mencampur era tabel
     * (log v169 patch ON arcade 39424 vs base 38272); index
     * filename.bin/Chunk patch tidak pernah efektif (v168). */
    private File effectiveApp0(String rel) {
        return new File(fs, "app0/" + rel);
    }

    /* Isi file internal Chunk (mis. Binary/Mission/arcade.bin) dari
     * data impor base: entri Chunk yang diindeks filename.bin base. */
    byte[] extractInternal(String internalPath) throws IOException {
        File fnames = effectiveApp0("Fnames/filename.bin");
        if (!fnames.isFile())
            throw new IOException("freebattle: " + fnames + " tidak ada; impor game dulu");
        byte[] index = readWhole(fnames, "filename.bin");
        if (index.length < 8) throw new IOException("freebattle: filename.bin rusak");
        int count = rd32(index, 4);
        if (count < 1 || count > 100000 || 8L + count * 8L > index.length)
            throw new IOException("freebattle: filename.bin count " + count + " tidak masuk akal");
        int chunk = -1, entry = -1;
        for (int i = 0; i < count; i++) {
            int nameOff = rd32(index, 8 + i * 8);
            int value = rd32(index, 8 + i * 8 + 4);
            if (nameOff < 0 || nameOff >= index.length) continue;
            int end = nameOff;
            while (end < index.length && index[end] != 0) end++;
            String name = new String(index, nameOff, end - nameOff, StandardCharsets.UTF_8);
            if (name.equals(internalPath)) {
                entry = value >>> 16;
                chunk = (value >>> 8) & 0xff;
                break;
            }
        }
        if (chunk < 0)
            throw new IOException("freebattle: " + internalPath + " tidak ada di filename.bin");
        File chunkBin = effectiveApp0(String.format("tpk/Chunk%02d.bin", chunk));
        File chunkTpk = effectiveApp0(String.format("tpk/Chunk%02d.tpk", chunk));
        if (!chunkBin.isFile() || !chunkTpk.isFile())
            throw new IOException("freebattle: Chunk" + chunk + " tidak lengkap di data impor");
        byte[] table = readWhole(chunkBin, chunkBin.getName());
        if (table.length < 16) throw new IOException("freebattle: " + chunkBin.getName() + " rusak");
        long entries = rd64(table, 8);
        if (entry < 0 || entry >= entries || 16L + entries * 16L > table.length)
            throw new IOException("freebattle: entri " + entry + " di luar " + chunkBin.getName());
        long size = rd64(table, 16 + entry * 16);
        long off = rd64(table, 16 + entry * 16 + 8);
        if (size <= 0 || size > (64L << 20) || off < 0)
            throw new IOException("freebattle: ukuran entri " + internalPath + " tidak masuk akal (" + size + ")");
        byte[] out = new byte[(int) size];
        try (RandomAccessFile raf = new RandomAccessFile(chunkTpk, "r")) {
            if (off + size > raf.length())
                throw new IOException("freebattle: entri " + internalPath + " melewati akhir Chunk");
            raf.seek(off);
            raf.readFully(out);
        }
        return out;
    }

    /* ---------------- util ---------------- */

    private static byte[] readWhole(File f, String what) throws IOException {
        long n = f.length();
        if (n <= 0 || n > (256L << 20))
            throw new IOException("freebattle: " + what + " ukuran tidak masuk akal (" + n + ")");
        byte[] out = new byte[(int) n];
        try (FileInputStream in = new FileInputStream(f)) {
            int got = 0;
            while (got < out.length) {
                int r = in.read(out, got, out.length - got);
                if (r < 0) throw new IOException("freebattle: " + what + " terpotong");
                got += r;
            }
        }
        return out;
    }

    private static void writeFile(File f, byte[] data) throws IOException {
        File parent = f.getParentFile();
        if (parent != null && !parent.isDirectory() && !parent.mkdirs())
            throw new IOException("freebattle: tidak bisa membuat " + parent);
        try (FileOutputStream o = new FileOutputStream(f)) { o.write(data); }
    }

    private static void copyTree(File src, File dst) throws IOException {
        if (src.isDirectory()) {
            if (!dst.isDirectory() && !dst.mkdirs())
                throw new IOException("freebattle: tidak bisa membuat " + dst);
            File[] kids = src.listFiles();
            if (kids != null) for (File k : kids) copyTree(k, new File(dst, k.getName()));
        } else if (src.isFile()) {
            /* file 0 byte sah di savedata0; readWhole menolaknya */
            writeFile(dst, src.length() == 0 ? new byte[0] : readWhole(src, src.getName()));
        }
    }

    private static void deleteTree(File f) throws IOException {
        if (f == null || !f.exists()) return;
        if (f.isDirectory()) {
            File[] kids = f.listFiles();
            if (kids != null) for (File k : kids) deleteTree(k);
        }
        if (!f.delete() && f.exists())
            throw new IOException("freebattle: tidak bisa menghapus " + f);
    }

    static int rd32(byte[] b, int off) {
        return (b[off] & 0xff) | (b[off + 1] & 0xff) << 8
             | (b[off + 2] & 0xff) << 16 | (b[off + 3] & 0xff) << 24;
    }
    static long rd64(byte[] b, int off) {
        return (rd32(b, off) & 0xffffffffL) | (long) rd32(b, off + 4) << 32;
    }
    static int rd16s(byte[] b, int off) {
        return (short) ((b[off] & 0xff) | (b[off + 1] & 0xff) << 8);
    }
    static void wr16(byte[] b, int off, int v) {
        b[off] = (byte) v;
        b[off + 1] = (byte) (v >>> 8);
    }
}
