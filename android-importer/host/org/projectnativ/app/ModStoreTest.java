/* Senran v117: host test ModStore (loader MODS).
 * javac -d /tmp/modtest src/.../ModStore.java host/.../ModStoreTest.java
 * java -cp /tmp/modtest org.projectnativ.app.ModStoreTest */
package org.projectnativ.app;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

public final class ModStoreTest {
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
        return new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8);
    }
    static void expectFail(ModStore store, byte[] z, String name, String what) {
        try {
            store.importZip(new ByteArrayInputStream(z), name);
            check(false, what + " (should fail)");
        } catch (IOException e) {
            check(true, what);
        }
    }

    static byte[] zipBytes(String[] names, byte[][] datas) throws IOException {
        ByteArrayOutputStream bos = new ByteArrayOutputStream();
        try (ZipOutputStream z = new ZipOutputStream(bos)) {
            for (int i = 0; i < names.length; i++) {
                z.putNextEntry(new ZipEntry(names[i]));
                z.write(datas[i]);
                z.closeEntry();
            }
        }
        return bos.toByteArray();
    }
    /* payload UZK1 kecil yang sah: 4 blob 8 byte + crc32 */
    static byte[] shirtPayload() {
        byte[] out = new byte[36 + 32];
        System.arraycopy("UZK1".getBytes(StandardCharsets.UTF_8), 0, out, 0, 4);
        for (int i = 0; i < 4; i++) {
            for (int k = 0; k < 8; k++) out[36 + 8 * i + k] = (byte) (i * 8 + k);
            java.util.zip.CRC32 c = new java.util.zip.CRC32();
            c.update(out, 36 + 8 * i, 8);
            long size = 8, crc = c.getValue();
            for (int k = 0; k < 4; k++) {
                out[4 + 8 * i + k] = (byte) (size >> (8 * k));
                out[8 + 8 * i + k] = (byte) (crc >> (8 * k));
            }
        }
        return out;
    }

    public static void main(String[] args) throws Exception {
        File fs = Files.createTempDirectory("modstore-test").toFile();
        /* app0 asli + update layer: tidak boleh berubah */
        new File(fs, "app0/data").mkdirs();
        try (FileOutputStream o = new FileOutputStream(new File(fs, "app0/data/a.cpk"))) {
            o.write("ORIGINAL".getBytes(StandardCharsets.UTF_8));
        }
        new File(fs, "repatch/00-update/data").mkdirs();
        try (FileOutputStream o = new FileOutputStream(new File(fs, "repatch/00-update/data/a.cpk"))) {
            o.write("UPDATE".getBytes(StandardCharsets.UTF_8));
        }
        ModStore store = new ModStore(fs);
        check(store.list().isEmpty(), "empty list, 00-update not a user mod");
        check(store.updatePresent() && store.updateEnabled(), "update present+enabled");

        /* impor polos seperti app0, tanpa manifest: default off */
        ModStore.ImportResult r1 = store.importZip(new ByteArrayInputStream(
                zip("data/a.cpk", "MOD-A", "data/b.cpk", "B")), "Ikaruga Costume.zip");
        check(!r1.replaced && !r1.mod.enabled, "new mod default off");
        check(r1.mod.folder.equals("010-ikaruga-costume"), "folder NNN-slug: " + r1.mod.folder);
        check(r1.mod.files == 2 && r1.mod.bytes == 6, "files/bytes counted");
        check(new File(fs, "repatch/010-ikaruga-costume.off").isFile(), ".off marker exists");
        check(read(new File(fs, "app0/data/a.cpk")).equals("ORIGINAL"), "app0 untouched");

        /* bungkus folder + mod.json */
        ModStore.ImportResult r2 = store.importZip(new ByteArrayInputStream(zip(
                "MyMod/mod.json", "{\"name\":\"Texture Pack\",\"version\":\"1.2\",\"author\":\"Nell\"}",
                "MyMod/data/a.cpk", "MOD-TEX")), "whatever.zip");
        check(r2.mod.folder.equals("020-texture-pack"), "manifest name slug: " + r2.mod.folder);
        check("Texture Pack".equals(r2.mod.displayName()) && "1.2".equals(r2.mod.version)
                && "Nell".equals(r2.mod.author), "manifest fields");
        check(read(new File(fs, "repatch/020-texture-pack/data/a.cpk")).equals("MOD-TEX"), "unwrap folder");

        /* awalan app0/ dan PCSE00787/ */
        ModStore.ImportResult r3 = store.importZip(new ByteArrayInputStream(
                zip("app0/data/c.cpk", "C")), "third.zip");
        check(new File(fs, "repatch/" + r3.mod.folder + "/data/c.cpk").isFile(), "app0/ prefix unwrap");
        ModStore.ImportResult r4 = store.importZip(new ByteArrayInputStream(
                zip("PCSE00787/data/d.cpk", "D")), "fourth.zip");
        check(new File(fs, "repatch/" + r4.mod.folder + "/data/d.cpk").isFile(), "PCSE00787/ prefix unwrap");

        /* nyala/mati */
        store.setEnabled(r1.mod, true);
        check(store.list().get(0).enabled, "enabled after setEnabled(true)");
        check(!new File(fs, "repatch/010-ikaruga-costume.off").exists(), "marker removed");
        store.setEnabled(store.list().get(0), false);
        check(!store.list().get(0).enabled, "disabled again");

        /* prioritas naik/turun + penanda ikut */
        store.setEnabled(store.list().get(1), true);           /* texture-pack on */
        check(store.move("020-texture-pack", -1), "move up");
        List<ModStore.Mod> mods = store.list();
        check(mods.get(0).slug.equals("texture-pack") && mods.get(0).enabled
                && mods.get(0).folder.equals("010-texture-pack"), "moved to top, still on");
        check(mods.get(1).slug.equals("ikaruga-costume") && !mods.get(1).enabled
                && mods.get(1).folder.equals("020-ikaruga-costume"), "other renumbered, still off");
        check(!store.move(mods.get(0).folder, -1), "move up at top = no-op");
        check(store.move(mods.get(0).folder, 1), "move down");
        check(store.list().get(0).slug.equals("ikaruga-costume"), "back to original order");

        /* impor ulang slug sama: ganti, keadaan dipertahankan, rollback aman */
        store.setEnabled(store.list().get(0), true);
        ModStore.ImportResult r1b = store.importZip(new ByteArrayInputStream(
                zip("data/a.cpk", "MOD-A2")), "Ikaruga Costume.zip");
        check(r1b.replaced && r1b.wasEnabled && r1b.mod.enabled, "replace keeps enabled");
        check(read(new File(fs, "repatch/010-ikaruga-costume/data/a.cpk")).equals("MOD-A2"), "replaced content");
        expectFail(store, zip("data/a.cpk", "X", "../evil", "E"), "Ikaruga Costume.zip", "zip-slip rejected");
        check(read(new File(fs, "repatch/010-ikaruga-costume/data/a.cpk")).equals("MOD-A2"),
                "failed replace rolls back, old mod intact");

        /* validasi */
        expectFail(store, zip("../evil.cpk", "E"), "evil.zip", "zip-slip ..");
        expectFail(store, zip("/abs.cpk", "E"), "evil.zip", "absolute path");
        expectFail(store, zip("data\\win.cpk", "E"), "evil.zip", "backslash path");
        expectFail(store, zip("data/A.cpk", "1", "data/a.cpk", "2"), "dup.zip", "duplicate case-insensitive");
        expectFail(store, zip("eboot.bin", "E"), "code.zip", "eboot.bin rejected");
        expectFail(store, zip("sce_module/lib.suprx", "E"), "code.zip", "sce_module rejected");
        expectFail(store, zip("data/x.self", "E"), "code.zip", ".self rejected");
        expectFail(store, zip("mod.json", "not json", "data/a.cpk", "A"), "bad.zip", "bad mod.json");
        expectFail(store, zip("mod.json", "{\"name\":123}", "data/a.cpk", "A"), "bad2.zip", "mod.json name not string");
        expectFail(store, zip("mod.json", "{\"name\":\"Only Manifest\"}"), "only.zip", "manifest only");
        expectFail(store, "not a zip".getBytes(StandardCharsets.UTF_8), "nope.zip", "not a zip");
        check(store.list().size() == 4, "no partial mods after failures: " + store.list().size());
        File[] kids = new File(fs, "repatch").listFiles();
        boolean stagingLeft = false;
        if (kids != null) for (File k : kids) if (k.getName().startsWith(".importing")) stagingLeft = true;
        check(!stagingLeft, "no staging left behind");

        /* v120 context_overlay: aturan sah diterima + terhitung */
        ModStore.ImportResult r5 = store.importZip(new ByteArrayInputStream(zip(
                "mod.json", "{\"name\":\"Ctx Mod\",\"version\":\"0.9.7\",\"description\":\"x {y} \\\"z\\\"\","
                        + "\"context_overlay\":{\"dressing_room\":{"
                        + "\"Model/Costume/Uniform/01_00_H.cat\":\"original\","
                        + "\"Model/Costume/FreeCos/01_00_L.cat\":\"original\"}}}",
                "Model/Costume/Uniform/01_00_H.cat", "U",
                "Model/Costume/FreeCos/01_00_L.cat", "F",
                "Model/Costume/Ninja/01_00_H.cat", "N")), "ctx.zip");
        check(r5.mod.contextRules == 2, "context_overlay rules counted: " + r5.mod.contextRules);
        check(store.list().stream().filter(m -> m.slug.equals("ctx-mod"))
                .findFirst().get().contextRules == 2, "context rules survive list()");
        check(r2.mod.contextRules == 0, "old manifest without context_overlay = 0 rules");
        /* aturan rusak ditolak saat impor, mod lama utuh */
        String ctxBase = "\"Model/Costume/Uniform/01_00_H.cat\":\"%s\"";
        expectFail(store, zip("mod.json", "{\"name\":\"Ctx Mod\",\"context_overlay\":{\"dressing\":{"
                        + String.format(ctxBase, "original") + "}}}",
                "Model/Costume/Uniform/01_00_H.cat", "U"), "ctx.zip", "unknown context rejected");
        expectFail(store, zip("mod.json", "{\"name\":\"Ctx Mod\",\"context_overlay\":{\"dressing_room\":{"
                        + String.format(ctxBase, "hide") + "}}}",
                "Model/Costume/Uniform/01_00_H.cat", "U"), "ctx.zip", "unknown action rejected");
        expectFail(store, zip("mod.json", "{\"name\":\"Ctx Mod\",\"context_overlay\":{\"dressing_room\":{"
                        + "\"Model/Costume/Uniform/01_00_L.cat\":\"original\"}}}",
                "Model/Costume/Uniform/01_00_H.cat", "U"), "ctx.zip",
                "rule for file not in zip rejected");
        expectFail(store, zip("mod.json", "{\"name\":\"Ctx Mod\",\"context_overlay\":{\"dressing_room\":{"
                        + "\"../evil.cat\":\"original\"}}}",
                "Model/Costume/Uniform/01_00_H.cat", "U"), "ctx.zip", "rule path .. rejected");
        expectFail(store, zip("mod.json", "{\"name\":\"Ctx Mod\",\"context_overlay\":{\"dressing_room\":{"
                        + "\"Model/Costume/Uniform/01_00_H.cat\":\"original\","
                        + "\"model/costume/uniform/01_00_h.cat\":\"original\"}}}",
                "Model/Costume/Uniform/01_00_H.cat", "U"), "ctx.zip", "duplicate rule rejected");
        expectFail(store, zip("mod.json", "{\"name\":\"Ctx Mod\",\"context_overlay\":[]}",
                "Model/Costume/Uniform/01_00_H.cat", "U"), "ctx.zip", "context_overlay not object rejected");
        check(read(new File(fs, "repatch/" + r5.mod.folder + "/Model/Costume/Ninja/01_00_H.cat"))
                .equals("N"), "failed context imports roll back, old mod intact");
        store.delete(r5.mod.folder);

        /* hapus */
        store.delete(store.list().get(3).folder);
        check(store.list().size() == 3, "delete removes mod");
        try { store.delete("00-update"); check(false, "delete 00-update refused"); }
        catch (IOException e) { check(true, "delete 00-update refused"); }
        check(read(new File(fs, "repatch/00-update/data/a.cpk")).equals("UPDATE"), "00-update untouched");
        check(read(new File(fs, "app0/data/a.cpk")).equals("ORIGINAL"), "app0 still untouched");

        /* v126 klasifikasi per karakter */
        ModStore.ImportResult rc1 = store.importZip(new ByteArrayInputStream(zip(
                "mod.json", "{\"name\":\"Miyabi Ikaruga\"}",
                "Model/Playable/pl01_00/pl01_00_H.cat", "F",
                "Model/Playable/wpn01/wpn01_H.cat", "W",
                "Model/Costume/Ninja/01_00_H.cat", "N",
                "Model/Costume/FreeCos/25_00_H.cat", "FC",
                "Ui/act_pl10_tex.cat", "UI")), "miyabi.zip");
        check(rc1.mod.characters.length == 1 && rc1.mod.characters[0] == 1
                && rc1.mod.forCharacter(1) && !rc1.mod.forCharacter(10)
                && !rc1.mod.forCharacter(ModStore.CHAR_GENERAL),
                "v126 Ikaruga classified, FreeCos25/act_pl10 not signals");
        ModStore.ImportResult rc2 = store.importZip(new ByteArrayInputStream(zip(
                "Model/Costume/Uniform/10_00_H.cat", "U",
                "Model/Playable/hr10/hr10_H.cat", "H")), "yumi.zip");
        check(rc2.mod.characters.length == 1 && rc2.mod.characters[0] == 10,
                "v126 Yumi (10) classified from Uniform/hr");
        ModStore.ImportResult rc3 = store.importZip(new ByteArrayInputStream(zip(
                "mod.json", "{\"name\":\"Duo\",\"character\":\"Yumi\"}",
                "Model/Costume/Ninja/01_00_H.cat", "N")), "duo.zip");
        check(rc3.mod.characters.length == 1 && rc3.mod.characters[0] == 10,
                "v126 mod.json character wins over paths");
        expectFail(store, zip("mod.json", "{\"name\":\"Bad\",\"character\":\"Naruto\"}",
                "data/a.cpk", "X"), "bad.zip", "v126 unknown character rejected");
        check(store.list().stream().filter(m -> m.slug.equals("ikaruga-costume"))
                .findFirst().get().forCharacter(ModStore.CHAR_GENERAL),
                "v126 no-signal mod is General");
        check(ModStore.classifyPaths(java.util.Arrays.asList(
                "Model/Costume/Swim/15_00_H.cat", "Model/Playable/pl01_00/pl01_00_H.cat",
                "data/x.cpk")).length == 2, "v126 multi-character paths");

        /* v182 delta runtime_patch: break_off hanya mod.json diterima */
        ModStore.ImportResult rd1 = store.importZip(new ByteArrayInputStream(zip(
                "mod.json", "{\"name\":\"Break Off Kecil\",\"runtime_patch\":{\"kind\":\"break_off\"}}")),
                "breakoff.zip");
        check("break_off".equals(rd1.mod.runtimePatch) && rd1.mod.files == 0
                && rd1.mod.forCharacter(ModStore.CHAR_GENERAL),
                "v182 break_off manifest-only diterima, grup Umum");
        /* kaos dengan payload UZK1 sah diterima */
        byte[] payload = shirtPayload();
        ModStore.ImportResult rd2 = store.importZip(new ByteArrayInputStream(zipBytes(
                new String[] {"mod.json", "runtime_patch/uzaki_textures.bin"},
                new byte[][] {("{\"name\":\"Kaos Kecil\",\"runtime_patch\":{\"kind\":\"uzaki_shirt\","
                        + "\"payload\":\"runtime_patch/uzaki_textures.bin\"}}")
                        .getBytes(StandardCharsets.UTF_8), payload})),
                "kaos.zip");
        check("uzaki_shirt".equals(rd2.mod.runtimePatch)
                && rd2.mod.forCharacter(ModStore.CHAR_GENERAL),
                "v182 uzaki_shirt + payload sah diterima, grup Umum");
        check(store.list().stream().filter(m -> m.slug.equals("ikaruga-costume"))
                .findFirst().get().runtimePatch == null,
                "v182 mod lama tanpa runtime_patch = null");
        expectFail(store, zip("mod.json",
                "{\"name\":\"Bad\",\"runtime_patch\":{\"kind\":\"terbang\"}}"),
                "bad.zip", "v182 kind tidak dikenal ditolak");
        expectFail(store, zip("mod.json",
                "{\"name\":\"Bad\",\"runtime_patch\":{\"kind\":\"uzaki_shirt\","
                        + "\"payload\":\"runtime_patch/uzaki_textures.bin\"}}"),
                "bad.zip", "v182 payload tidak ada di zip ditolak");
        byte[] badPayload = shirtPayload(); badPayload[40] ^= 1;
        expectFail(store, zipBytes(
                new String[] {"mod.json", "runtime_patch/uzaki_textures.bin"},
                new byte[][] {("{\"name\":\"Bad\",\"runtime_patch\":{\"kind\":\"uzaki_shirt\","
                        + "\"payload\":\"runtime_patch/uzaki_textures.bin\"}}")
                        .getBytes(StandardCharsets.UTF_8), badPayload}),
                "bad.zip", "v182 payload crc rusak ditolak");
        expectFail(store, zip("mod.json",
                "{\"name\":\"Bad\",\"runtime_patch\":{\"kind\":\"break_off\","
                        + "\"payload\":\"runtime_patch/x.bin\"}}",
                "runtime_patch/x.bin", "X"),
                "bad.zip", "v182 break_off dengan payload ditolak");
        expectFail(store, zip("mod.json",
                "{\"name\":\"Bad\",\"state_patch\":{},\"runtime_patch\":{\"kind\":\"break_off\"}}"),
                "bad.zip", "v182 runtime_patch + state_patch ditolak");
        expectFail(store, zip("mod.json",
                "{\"name\":\"Bad\",\"runtime_patch\":{\"kind\":\"break_off\"},"
                        + "\"runtime_patch\":{\"kind\":\"break_off\"}}"),
                "bad.zip", "v182 runtime_patch ganda ditolak");
        expectFail(store, zip("mod.json",
                "{\"name\":\"Bad\",\"runtime_patch\":{\"kind\":\"uzaki_shirt\","
                        + "\"payload\":\"../evil.bin\"}}", "data/a.cpk", "A"),
                "bad.zip", "v182 payload jalur .. ditolak");
        check(store.list().stream().filter(m -> m.slug.equals("break-off-kecil"))
                .findFirst().get().runtimePatch.equals("break_off"),
                "v182 impor gagal tidak merusak mod delta lama");

        /* v185 hierarki Umum/Karakter/Kostum/Lainnya */
        check(rc1.mod.group == ModStore.GROUP_KARAKTER
                && rc1.mod.primaryCharacter == 1,
                "v185 Miyabi playable+costume -> Karakter/Ikaruga");
        check(rd1.mod.group == ModStore.GROUP_UMUM
                && rd2.mod.group == ModStore.GROUP_UMUM,
                "v185 kaos/BreakOff runtime universal -> Umum");
        check(ModStore.classify(java.util.Arrays.asList(
                "Model/Costume/Uniform/07_00_H.cat"), 7, false, false).group
                == ModStore.GROUP_KOSTUM,
                "v185 sweater Hikage kostum saja -> Kostum");
        check(ModStore.classify(java.util.Arrays.asList(
                "Model/Costume/FreeCos/25_00_H.cat"), -2, false, false).group
                == ModStore.GROUP_KOSTUM,
                "v185 FreeCos saja -> Kostum");
        check(ModStore.classify(java.util.Arrays.asList(
                "Model/Costume/Ninja/01_00_H.cat",
                "Model/Costume/Ninja/02_00_H.cat",
                "Model/Costume/FreeCos/25_00_H.cat"), -2, false, false).group
                == ModStore.GROUP_KOSTUM,
                "v185 pack kostum multi -> Kostum sekali");
        check(ModStore.classify(java.util.Arrays.asList(
                "Model/Playable/pl12_00/pl12_00_H.cat"), -2, false, false).primaryCharacter == 12,
                "v185 Gintoki pl12 -> Karakter/Yozakura");
        check(ModStore.classify(java.util.Arrays.asList(
                "Model/Playable/pl01_00/a.cat", "Model/Playable/pl01_00/b.cat",
                "Model/Playable/pl10_00/a.cat"), -2, false, false).primaryCharacter == 1,
                "v185 dua karakter -> utama terbanyak");
        check(ModStore.classify(java.util.Arrays.asList(
                "Model/Playable/pl00_00/a.cat", "Model/Playable/pl01_00/a.cat",
                "Model/Playable/pl02_00/a.cat", "Model/Playable/pl03_00/a.cat",
                "Model/Playable/pl04_00/a.cat", "Model/Playable/pl05_00/a.cat"),
                -2, false, false).group == ModStore.GROUP_UMUM,
                "v185 pack >=6 karakter -> Umum");
        check(ModStore.classify(java.util.Arrays.asList(
                "Ui/Text/text.cat", "Movie/op.pmf"), -2, false, false).group
                == ModStore.GROUP_UMUM,
                "v185 patch bahasa Ui/Text -> Umum");
        check(ModStore.classify(java.util.Arrays.asList(
                "Ui/act_pl01_tex.cat"), -2, false, false).group
                == ModStore.GROUP_LAINNYA
                && ModStore.classify(java.util.Arrays.asList(
                "Model/Field/bg10.cat"), -2, false, false).group
                == ModStore.GROUP_LAINNYA
                && ModStore.classify(java.util.Arrays.asList(
                "data/x.cpk"), -2, false, false).group
                == ModStore.GROUP_LAINNYA,
                "v185 portrait/field/unknown -> Lainnya");
        check(ModStore.classify(java.util.Arrays.asList(
                "Model/Costume/Uniform/18_00_H.cat",
                "Model/Playable/pl18_00/a.cat"), 18, false, true).group
                == ModStore.GROUP_KARAKTER,
                "v185 context body -> Karakter bukan Kostum");
        {
            int sum = 0;
            for (int g = 0; g < 4; g++)
                for (ModStore.Mod m : store.list()) if (m.forGroup(g)) sum++;
            check(sum == store.list().size(),
                    "v185 partisi grup: tiap mod tepat satu grup");
        }

        /* v194 reorder drag & drop: satu commit permutasi, .off ikut,
         * urutan sama no-op, bukan permutasi ditolak tanpa sentuh disk */
        {
            List<ModStore.Mod> before = store.list();
            check(before.size() >= 3, "v194 reorder fixture >=3 mods");
            java.util.Map<String, Boolean> enabledBySlug = new java.util.HashMap<>();
            java.util.List<String> folders = new java.util.ArrayList<>();
            for (ModStore.Mod m : before) {
                enabledBySlug.put(m.slug, m.enabled);
                folders.add(m.folder);
            }
            check(!store.reorder(folders), "v194 reorder same order = no-op");
            java.util.List<String> reversed = new java.util.ArrayList<>(folders);
            java.util.Collections.reverse(reversed);
            check(store.reorder(reversed), "v194 reorder reversed commits");
            List<ModStore.Mod> after = store.list();
            boolean orderOk = after.size() == before.size();
            for (int i = 0; i < after.size() && orderOk; i++) {
                ModStore.Mod want = before.get(before.size() - 1 - i);
                ModStore.Mod got = after.get(i);
                orderOk = got.slug.equals(want.slug)
                        && got.enabled == enabledBySlug.get(got.slug)
                        && got.priority == (i + 1) * 10
                        && got.folder.equals(String.format("%03d-%s", (i + 1) * 10, got.slug))
                        && new File(fs, "repatch/" + got.folder + ".off").isFile() == !got.enabled;
            }
            check(orderOk, "v194 reorder order/priority/.off preserved");
            check(new File(fs, "repatch/00-update/data/a.cpk").isFile(),
                    "v194 reorder leaves 00-update alone");
            java.util.List<String> cur = new java.util.ArrayList<>();
            for (ModStore.Mod m : after) cur.add(m.folder);
            java.util.List<java.util.List<String>> bad = new java.util.ArrayList<>();
            bad.add(cur.subList(0, cur.size() - 1));                 /* hilang satu */
            java.util.List<String> dup = new java.util.ArrayList<>(cur);
            dup.set(1, dup.get(0)); bad.add(dup);                    /* duplikat */
            java.util.List<String> foreign = new java.util.ArrayList<>(cur);
            foreign.set(0, "010-bukan-mod"); bad.add(foreign);       /* nama asing */
            bad.add(null);
            for (java.util.List<String> b : bad) {
                try { store.reorder(b); check(false, "v194 reorder non-permutation refused"); }
                catch (IOException e) { check(true, "v194 reorder non-permutation refused"); }
            }
            java.util.List<String> still = new java.util.ArrayList<>();
            for (ModStore.Mod m : store.list()) still.add(m.folder);
            check(still.equals(cur), "v194 failed reorder leaves order untouched");
        }

        System.out.println("modstore: " + checks + " checks, " + failed + " failed");
        if (failed != 0) System.exit(1);
    }
}
