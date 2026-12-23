/* Host test SettingsStore: default texture_budget_mb 256 MB di semua
 * perangkat (2026-12-22), pilihan tersimpan pengguna tetap dihormati.
 * SettingsStore mengimpor kelas Android, jadi kompilasi + jalan perlu
 * android.jar di classpath (method Android tidak pernah dipanggil:
 * konstruktor File + get/validate murni file/katalog).
 *   javac -cp toolchain-android/sdk/platforms/android-36/android.jar \
 *     -d /tmp/settingsstore-test \
 *     android-importer/src/org/projectnativ/app/SettingsStore.java \
 *     android-importer/host/org/projectnativ/app/SettingsStoreTest.java
 *   java -cp /tmp/settingsstore-test:toolchain-android/sdk/platforms/android-36/android.jar \
 *     org.projectnativ.app.SettingsStoreTest */
package org.projectnativ.app;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

public final class SettingsStoreTest {
    static int checks, failed;
    static void check(boolean c, String what) {
        checks++;
        if (!c) { failed++; System.out.println("FAIL " + what); }
    }

    static SettingsStore store(File dir, String gameIni) throws Exception {
        File game = new File(dir, "game-settings.ini");
        File shared = new File(dir, "shared-settings.ini");
        if (gameIni == null) Files.deleteIfExists(game.toPath());
        else Files.write(game.toPath(), gameIni.getBytes(StandardCharsets.UTF_8));
        Files.deleteIfExists(shared.toPath());
        return new SettingsStore(game, shared);
    }

    public static void main(String[] args) throws Exception {
        File dir = Files.createTempDirectory("settingsstore-test").toFile();

        /* Katalog: default 256, rentang pilihan tetap 160..512. */
        SettingsStore.Def def = null;
        for (SettingsStore.Def d : SettingsStore.CATALOG)
            if ("texture_budget_mb".equals(d.key)) def = d;
        check(def != null, "texture_budget_mb ada di katalog");
        check(def != null && "256".equals(def.def),
                "default katalog 256 (dapat " + (def == null ? "null" : def.def) + ")");
        check(def != null && def.min == 160 && def.max == 512,
                "rentang pilihan tetap 160..512");

        /* Fresh / belum pernah tersimpan: 256, apa pun fallback pemanggil. */
        SettingsStore fresh = store(dir, null);
        check(!fresh.has("texture_budget_mb"), "fresh: belum tersimpan");
        check(fresh.getInt("texture_budget_mb", 256) == 256,
                "fresh: efektif 256");
        check("256".equals(fresh.get("texture_budget_mb")),
                "fresh: get() 256");

        /* Tersimpan 512 dihormati: tidak dimigrasi/diturunkan paksa. */
        SettingsStore saved512 = store(dir, "texture_budget_mb = 512\n");
        check(saved512.has("texture_budget_mb"), "tersimpan 512: has()");
        check(saved512.getInt("texture_budget_mb", 256) == 512,
                "tersimpan 512 tetap 512");

        /* Tersimpan 256 dihormati: tidak dinaikkan paksa (migrasi v156 pensiun). */
        SettingsStore saved256 = store(dir, "texture_budget_mb = 256\n");
        check(saved256.getInt("texture_budget_mb", 256) == 256,
                "tersimpan 256 tetap 256");

        /* Nilai tersimpan lain dalam rentang tetap menang atas default. */
        SettingsStore saved384 = store(dir, "texture_budget_mb = 384\n");
        check(saved384.getInt("texture_budget_mb", 256) == 384,
                "tersimpan 384 tetap 384");

        /* Validasi pilihan: 512 sah, di atas rentang di-clamp ke 512
         * (bukan default), di bawah rentang ke 160. */
        check("512".equals(SettingsStore.validate("texture_budget_mb", "512")),
                "validate 512 sah");
        check("512".equals(SettingsStore.validate("texture_budget_mb", "1024")),
                "validate 1024 clamp 512");
        check("160".equals(SettingsStore.validate("texture_budget_mb", "64")),
                "validate 64 clamp 160");

        /* Preset: texture budget tidak ditimpa preset mana pun;
         * Lowest menulis 256 eksplisit (applyLowest, perlu Context
         * Android jadi tidak dijalankan di host). */
        for (String preset : new String[] {"seimbang", "performa", "maksimal", "vita3k", "lowest"})
            check(!SettingsStore.presetShadowedKeys(preset).contains("texture_budget_mb"),
                    "preset " + preset + " tidak menimpa texture_budget_mb");

        System.out.println("SettingsStoreTest: " + checks + " checks, " + failed + " failed");
        if (failed > 0) System.exit(1);
    }
}
