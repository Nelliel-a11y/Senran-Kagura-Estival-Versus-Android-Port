/* Senran v117: loader MODS (zip) di atas overlay repatch yang sudah ada.
 *
 * Mod pengguna tinggal di fs/repatch/NNN-<slug>/ (NNN = prioritas,
 * 010 paling menang), lapisan data update di fs/repatch/00-update
 * selalu kalah dari mod pengguna (repatch.h mengurutkannya terakhir),
 * dan app0 asli tidak pernah ditulis. Mod mati selama file penanda
 * fs/repatch/NNN-<slug>.off ada; impor baru selalu mati (default off)
 * dan perubahan berlaku mulai Main berikutnya (runtime memindai
 * repatch sekali per proses).
 *
 * Impor .zip divalidasi penuh di folder staging tersembunyi
 * (.importing-*; repatch_name_ok menolak nama berawalan titik, jadi
 * staging tidak pernah terbaca game) lalu dipasang dengan rename:
 * gagal di tengah = staging dibuang, mod lama utuh (atomic rollback).
 * Isi zip = file data seperti di app0: (mis. data/...), boleh dibungkus
 * satu folder teratas yang berisi mod.json, atau awalan app0/ /
 * PCSE00787/. mod.json opsional: {"name","version","author",
 * "description"}; tanpa manifest nama diambil dari nama file zip.
 * File kode ditolak seluruh impornya (eboot.bin, sce_module/,
 * .self/.suprx/.elf/.sprx -- sama seperti repatch_blocked), begitu
 * juga zip-slip (../, absolut, backslash), entri duplikat
 * (case-insensitive), dan zip yang terlalu besar.
 *
 * v120 context_overlay (opsional di mod.json): aturan per-konteks
 * untuk overlay per-entry Chunk, mis.
 *   {"context_overlay":{"dressing_room":{
 *      "Model/Costume/Uniform/01_00_H.cat":"original"}}}
 * Artinya: selama runtime mendeteksi konteks dressing_room, entri
 * itu disajikan dari byte asli game (di-padding ke ukuran entri mod
 * bila virtual-append v119), bukan byte mod; di luar konteks itu
 * mod berlaku normal. Konteks/aksi tak dikenal, jalur tidak valid,
 * duplikat, atau jalur yang file-nya tidak ada di zip ditolak saat
 * impor (bukan diam-diam tidak bekerja di game). Deteksi konteks +
 * penyajian byte asli ada di runtime native (repatch.h); kelas ini
 * hanya memvalidasi + menghitung aturan untuk daftar MODS.
 *
 * v126 klasifikasi per karakter (tombol karakter di MODS launcher +
 * Game > MODS, supaya daftar tidak menuh-menuhin setting): mod
 * dikelompokkan dari path file-nya -- Model/Playable/plNN, wpnNN,
 * hrNN, Model/Costume/Uniform|Ninja|Swim/NN_ (NN = id karakter
 * 0..24, urutan CHAR_NAMES sama dengan FreeBattleStore; pl01 =
 * Ikaruga). FreeCos/NN_ TIDAK dihitung (NN di sana id costume,
 * mis. FreeCos/25), Ui/act_plNN juga tidak (portrait semua karakter
 * dipad). Mod yang menyentuh beberapa karakter tampil di semua
 * tombol karakter itu; tanpa sinyal karakter = grup Umum (-1).
 * mod.json boleh menegaskan: {"character":"Ikaruga"} (nama atau
 * angka id sebagai string); nama tidak dikenal ditolak saat impor.
 *
 * v182 delta mod kecil (runtime_patch): mod.json boleh mendeklarasikan
 *   {"runtime_patch":{"kind":"uzaki_shirt",
 *                     "payload":"runtime_patch/uzaki_textures.bin"}}
 *   {"runtime_patch":{"kind":"break_off"}}
 * Runtime native mensintesis/meretag CAT kostum saat serve (kaos
 * SUGOI DEKAI dari donor game pengguna + payload tekstur kecil; Break
 * Off retag BRK0-2=NTRL sesudah mod pemenang), jadi zip-nya kecil
 * (break_off bahkan hanya mod.json, tanpa file data). Kelas ini
 * memvalidasi deklarasi + payload (format UZK1: magic, 4 blob
 * size+crc32) saat impor; kind/payload tak dikenal, payload hilang/
 * rusak, atau gabungan dengan state_patch lama ditolak. Mod lama
 * tanpa runtime_patch tidak berubah; mod state_patch lama tetap
 * diimpor tapi diabaikan runtime seperti v138.
 *
 * Kelas ini murni Java (tanpa Android) supaya bisa diuji di host:
 * android-importer/host/org/projectnativ/app/ModStoreTest.java. */
package org.projectnativ.app;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Random;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

public final class ModStore {
    public static final String UPDATE_DIR = "00-update";
    /* v139: overlay Free Battle (FreeBattleStore.MOD_FOLDER) bukan mod
     * pengguna: tidak tampil di daftar MODS dan tidak ikut renumber
     * move()/impor, supaya tetap 005- (menang atas mod pengguna 010+)
     * dan FreeBattleStore.current() tetap menemukannya. Diatur hanya
     * lewat halaman FREE BATTLE. Sebelumnya folder ini ikut list()
     * (masuk grup Umum) dan satu kali geser prioritas mod mana pun
     * menomorinya ulang jadi 010+/020+ sehingga Free Battle putus. */
    public static final String FREEBATTLE_DIR = "005-freebattle";
    /* v126: id karakter = NN pada plNN/wpnNN/costume NN_ (pl01=Ikaruga) */
    public static final int CHAR_GENERAL = -1;
    /* v185 hierarki MODS Nelliel: Umum/Karakter/Kostum/Lainnya.
     * Satu mod satu grup atas; Karakter satu karakter utama.
     * Klasifikasi tampilan saja, on/off + prioritas global
     * tidak berubah. */
    public static final int GROUP_UMUM = 0;
    public static final int GROUP_KARAKTER = 1;
    public static final int GROUP_KOSTUM = 2;
    public static final int GROUP_LAINNYA = 3;
    public static final String[] CHAR_NAMES = {
        "Asuka", "Ikaruga", "Katsuragi", "Yagyu", "Hibari",
        "Homura", "Yomi", "Hikage", "Mirai", "Haruka",
        "Yumi", "Murakumo", "Yozakura", "Shiki", "Minori",
        "Miyabi", "Murasaki", "Imu", "Ryobi", "Ryona",
        "Jasmine", "Ryoki", "Renka", "Hanabi", "Kafuru",
    };
    static final int MAX_ENTRIES = 10000;
    static final long MAX_TOTAL_BYTES = 2L << 30;        /* 2 GiB terurai */
    static final long MAX_FILE_BYTES = 512L << 20;       /* 512 MiB per file */
    static final int MAX_MANIFEST_BYTES = 64 << 10;
    static final int MAX_MODS = 31;                      /* REPATCH_MAX 32 dikurangi 00-update; 005-freebattle dihitung terpisah saat impor */

    private final File root;   /* fs/repatch */

    public ModStore(File fsDir) {
        this.root = new File(fsDir, "repatch");
    }

    public File root() { return root; }

    public static final class Mod {
        public String folder;      /* NNN-slug */
        public String slug;
        public int priority;       /* NNN, kecil = menang */
        public boolean enabled;
        public String name, version, author, description;
        public int files;
        public long bytes;
        public int contextRules;   /* v120: jumlah aturan context_overlay di mod.json (0 = tidak ada) */
        public String runtimePatch; /* v182: kind runtime_patch ("uzaki_shirt"/"break_off") atau null */
        public int[] characters = new int[0];  /* v126 sinyal karakter; label sekunder */
        public int group = GROUP_LAINNYA;      /* v185 grup atas MODS */
        public int primaryCharacter = CHAR_GENERAL; /* Karakter: rumah; Kostum: label bila tunggal */
        public boolean forCharacter(int id) {
            if (id == CHAR_GENERAL) return characters.length == 0;
            for (int c : characters) if (c == id) return true;
            return false;
        }
        public boolean forGroup(int g) { return group == g; }
        public boolean forPrimaryCharacter(int id) {
            return group == GROUP_KARAKTER && primaryCharacter == id;
        }
        public String displayName() {
            return name != null && !name.trim().isEmpty() ? name.trim() : slug;
        }
    }

    public static final class ImportResult {
        public Mod mod;
        public boolean replaced;
        public boolean wasEnabled;
    }

    /* ---------------- daftar ---------------- */

    public List<Mod> list() {
        List<Mod> out = new ArrayList<>();
        File[] kids = root.listFiles();
        if (kids == null) return out;
        for (File k : kids) {
            if (!k.isDirectory()) continue;
            String n = k.getName();
            if (n.startsWith(".") || UPDATE_DIR.equals(n) || FREEBATTLE_DIR.equals(n)) continue;
            /* v143: sisa renumber 010/020-freebattle (overlay Free
             * Battle lama, ada freebattle.json) bukan mod pengguna:
             * jangan tampil duplikat di MODS / ikut renumber. */
            if (n.endsWith("-freebattle") && new File(k, "freebattle.json").isFile()) continue;
            if (!nameOk(n)) continue;
            out.add(readMod(k));
        }
        Collections.sort(out, (a, b) -> {
            int c = Integer.compare(a.priority, b.priority);
            return c != 0 ? c : a.folder.compareTo(b.folder);
        });
        return out;
    }

    public boolean updatePresent() { return new File(root, UPDATE_DIR).isDirectory(); }
    public boolean updateEnabled() {
        return updatePresent() && !new File(root, UPDATE_DIR + ".off").isFile();
    }

    private Mod readMod(File dir) {
        Mod m = new Mod();
        m.folder = dir.getName();
        m.priority = priorityOf(m.folder);
        m.slug = slugOf(m.folder);
        m.enabled = !offMarker(m.folder).isFile();
        String[] meta = readManifest(new File(dir, "mod.json"));
        if (meta != null) {
            m.name = meta[0]; m.version = meta[1]; m.author = meta[2]; m.description = meta[3];
        }
        try { m.contextRules = contextRulesOf(new File(dir, "mod.json")).size(); }
        catch (Exception e) { m.contextRules = 0; }   /* daftar tetap tampil; impor yang memvalidasi ketat */
        try {
            String[] rp = runtimePatchOf(new File(dir, "mod.json"));
            m.runtimePatch = rp != null ? rp[0] : null;
        } catch (Exception e) { m.runtimePatch = null; }
        {
            List<String> paths = new ArrayList<>();
            collect(dir, dir, paths);
            int manifestChar = meta != null && meta.length > 4 && meta[4] != null
                    ? characterIdOfName(meta[4]) : -2;
            Classification cl = classify(paths, manifestChar,
                    m.runtimePatch != null, m.contextRules > 0);
            m.characters = cl.characters;
            m.group = cl.group;
            m.primaryCharacter = cl.primaryCharacter;
        }
        long[] stat = readStat(new File(dir, ".senran-mod.json"));
        if (stat != null) { m.files = (int) stat[0]; m.bytes = stat[1]; }
        else {
            long[] acc = new long[2];
            walkStat(dir, acc, 200000);
            m.files = (int) acc[0]; m.bytes = acc[1];
        }
        return m;
    }

    private File offMarker(String folder) { return new File(root, folder + ".off"); }

    static int priorityOf(String folder) {
        if (folder.length() > 4 && folder.charAt(3) == '-'
                && Character.isDigit(folder.charAt(0)) && Character.isDigit(folder.charAt(1))
                && Character.isDigit(folder.charAt(2)))
            return Integer.parseInt(folder.substring(0, 3));
        return 500;   /* folder lama tanpa awalan: di tengah, dinormalkan saat urutan diubah */
    }

    static String slugOf(String folder) {
        return priorityOf(folder) != 500 || (folder.length() > 4 && folder.charAt(3) == '-')
                ? folder.substring(4) : folder;
    }

    /* sama seperti repatch_name_ok di runtime */
    static boolean nameOk(String n) {
        if (n == null || n.isEmpty() || n.length() > 64) return false;
        if (n.startsWith(".") || n.contains("/") || n.contains("\\") || n.contains(":")) return false;
        return !n.toLowerCase(Locale.ROOT).endsWith(".off");
    }

    /* ---------------- v126 klasifikasi karakter ---------------- */

    /** Id karakter dari satu path internal mod, atau CHAR_GENERAL.
     *  Hanya sinyal kuat; FreeCos/act_pl sengaja bukan sinyal. */
    static int characterOfPath(String rel) {
        if (rel == null) return CHAR_GENERAL;
        String p = rel.replace('\\', '/').toLowerCase(Locale.ROOT);
        String[] seg = p.split("/");
        for (int i = 0; i + 1 < seg.length; i++) {
            if (seg[i].equals("playable")) {
                int id = prefixedId(seg[i + 1], "pl");
                if (id < 0) id = prefixedId(seg[i + 1], "wpn");
                if (id < 0) id = prefixedId(seg[i + 1], "hr");
                if (id >= 0) return id;
            }
            if (seg[i].equals("costume") && i + 2 < seg.length
                    && (seg[i + 1].equals("uniform") || seg[i + 1].equals("ninja")
                        || seg[i + 1].equals("swim"))) {
                int id = leadingId(seg[i + 2]);
                if (id >= 0) return id;
            }
        }
        return CHAR_GENERAL;
    }
    private static int prefixedId(String seg, String prefix) {
        if (!seg.startsWith(prefix)) return -1;
        String rest = seg.substring(prefix.length());
        if (rest.length() < 2 || !Character.isDigit(rest.charAt(0))
                || !Character.isDigit(rest.charAt(1))) return -1;
        if (rest.length() > 2 && Character.isDigit(rest.charAt(2))) return -1;
        int id = Integer.parseInt(rest.substring(0, 2));
        return id < CHAR_NAMES.length ? id : -1;
    }
    private static int leadingId(String seg) {
        if (seg.length() < 3 || !Character.isDigit(seg.charAt(0))
                || !Character.isDigit(seg.charAt(1)) || seg.charAt(2) != '_') return -1;
        int id = Integer.parseInt(seg.substring(0, 2));
        return id < CHAR_NAMES.length ? id : -1;
    }
    /** Semua karakter yang disentuh daftar path (urut id, tanpa duplikat). */
    static int[] classifyPaths(List<String> paths) {
        boolean[] hit = new boolean[CHAR_NAMES.length];
        for (String rel : paths) {
            int id = characterOfPath(rel);
            if (id >= 0) hit[id] = true;
        }
        int n = 0;
        for (boolean h : hit) if (h) n++;
        int[] out = new int[n];
        for (int i = 0, k = 0; i < hit.length; i++) if (hit[i]) out[k++] = i;
        return out;
    }
    static final class Classification {
        int group = GROUP_LAINNYA;
        int primaryCharacter = CHAR_GENERAL;
        int[] characters = new int[0];
    }
    private static boolean segHas(String[] seg, String a) {
        for (String x : seg) if (x.equals(a)) return true;
        return false;
    }
    private static boolean segPair(String[] seg, String a, String b) {
        for (int i = 0; i + 1 < seg.length; i++)
            if (seg[i].equals(a) && seg[i + 1].equals(b)) return true;
        return false;
    }
    /** v185 klasifikasi hierarki MODS (cermin mods_classify.h):
     * runtime_patch universal -> Umum; context_overlay body ->
     * Karakter; kostum saja -> Kostum; sinyal karakter ->
     * Karakter karakter utama (>=6 karakter tanpa manifest ->
     * Umum); patch teks Ui/Text -> Umum; sisanya Lainnya. */
    static Classification classify(List<String> paths, int manifestChar,
                                   boolean runtimePatch, boolean contextOverlay) {
        Classification out = new Classification();
        int[] counts = new int[CHAR_NAMES.length];
        int costume = 0, playable = 0, text = 0, otherData = 0, nonUiData = 0;
        for (String rel : paths) {
            if (rel == null) continue;
            String p = rel.replace('\\', '/').toLowerCase(Locale.ROOT);
            String[] seg = p.split("/");
            int id = characterOfPath(rel);
            if (id >= 0) counts[id]++;
            boolean metaFile = p.equals("mod.json") || p.equals(".senran-mod.json")
                    || p.startsWith("runtime_patch/");
            if (metaFile) continue;
            boolean isCostume = segPair(seg, "model", "costume")
                    || segPair(seg, "model", "accessory");
            boolean isPlayable = false;
            for (int i = 0; i + 1 < seg.length; i++)
                if (seg[i].equals("playable")
                        && (prefixedId(seg[i + 1], "pl") >= 0
                            || prefixedId(seg[i + 1], "wpn") >= 0
                            || prefixedId(seg[i + 1], "hr") >= 0))
                    isPlayable = true;
            boolean isUi = segHas(seg, "ui");
            boolean isMovie = segHas(seg, "movie");
            if (isCostume) costume++;
            if (isPlayable) playable++;
            if (segPair(seg, "ui", "text")) text++;
            if (!isCostume && !isPlayable) otherData++;
            if (!isUi && !isMovie) nonUiData++;
        }
        int distinct = 0, strongest = -1;
        for (int i = 0; i < counts.length; i++) if (counts[i] > 0) {
            distinct++;
            if (strongest < 0 || counts[i] > counts[strongest]) strongest = i;
        }
        if (manifestChar >= 0 && manifestChar < CHAR_NAMES.length) {
            out.characters = new int[] {manifestChar};
        } else {
            out.characters = new int[distinct];
            for (int i = 0, k = 0; i < counts.length; i++)
                if (counts[i] > 0) out.characters[k++] = i;
        }
        int primary = manifestChar >= 0 && manifestChar < CHAR_NAMES.length
                ? manifestChar : strongest;
        if (runtimePatch) {
            out.group = GROUP_UMUM;
        } else if (contextOverlay) {
            out.group = GROUP_KARAKTER;
            out.primaryCharacter = primary >= 0 ? primary : 1;
        } else if (costume > 0 && playable == 0 && nonUiData == costume) {
            out.group = GROUP_KOSTUM;
            out.primaryCharacter = distinct == 1 || manifestChar >= 0
                    ? primary : CHAR_GENERAL;
        } else if (primary >= 0) {
            if (manifestChar < 0 && distinct >= 6) out.group = GROUP_UMUM;
            else {
                out.group = GROUP_KARAKTER;
                out.primaryCharacter = primary;
            }
        } else if (text > 0 && nonUiData == 0) {
            out.group = GROUP_UMUM;
        } else {
            out.group = GROUP_LAINNYA;
        }
        return out;
    }
    /** "Ikaruga" / "1" / "01" -> id; -2 = tidak dikenal. */
    static int characterIdOfName(String name) {
        if (name == null) return -2;
        String t = name.trim();
        for (int i = 0; i < CHAR_NAMES.length; i++)
            if (CHAR_NAMES[i].equalsIgnoreCase(t)) return i;
        try {
            int id = Integer.parseInt(t);
            return id >= 0 && id < CHAR_NAMES.length ? id : -2;
        } catch (NumberFormatException e) { return -2; }
    }
    public static String characterName(int id) {
        return id >= 0 && id < CHAR_NAMES.length ? CHAR_NAMES[id] : "Umum";
    }
    /** Karakter mod terpasang: manifest "character" menang, selain itu
     *  klasifikasi path file di folder mod. */
    private int[] charactersOf(File dir, String[] meta) {
        if (meta != null && meta.length > 4 && meta[4] != null) {
            int id = characterIdOfName(meta[4]);
            if (id >= 0) return new int[] {id};
        }
        List<String> paths = new ArrayList<>();
        collect(dir, dir, paths);
        return classifyPaths(paths);
    }

    /* ---------------- nyala/mati, urutan, hapus ---------------- */

    public void setEnabled(Mod m, boolean on) throws IOException {
        File marker = offMarker(m.folder);
        if (on) {
            if (marker.exists() && !marker.delete())
                throw new IOException("penanda .off tidak bisa dihapus: " + m.folder);
        } else if (!marker.exists()) {
            root.mkdirs();
            File tmp = new File(root, "." + m.folder + ".off.tmp-" + rand());
            if (!tmp.createNewFile() || !tmp.renameTo(marker)) {
                tmp.delete();
                if (!marker.exists()) throw new IOException("penanda .off tidak bisa dibuat: " + m.folder);
            }
        }
        m.enabled = on;
    }

    /** Geser prioritas satu langkah (dir -1 = naik/menang, +1 = turun).
     *  Urutannya GLOBAL semua mod pengguna (tukar dengan tetangga di
     *  daftar global, bisa beda grup karakter); 00-update dan
     *  005-freebattle tidak ikut. Semua mod pengguna dinomori ulang
     *  010,020,... dengan rename dua fase; gagal di tengah = usaha
     *  rollback ke nama semula. */
    public boolean move(String folder, int dir) throws IOException {
        List<Mod> mods = list();
        int i = -1;
        for (int k = 0; k < mods.size(); k++) if (mods.get(k).folder.equals(folder)) i = k;
        if (i < 0) throw new IOException("mod tidak ditemukan: " + folder);
        int j = i + dir;
        if (j < 0 || j >= mods.size()) return false;
        Collections.swap(mods, i, j);
        renumber(mods);
        return true;
    }

    /** v194: terapkan urutan prioritas global baru dalam SATU commit
     * (drag & drop Prioritas global di launcher): folders harus permutasi
     * persis daftar mod pengguna sekarang (nama folder NNN-slug saat drag
     * dimulai) -- ukuran sama, tanpa duplikat, tanpa nama asing/hilang --
     * kalau tidak, IOException dan tidak ada folder yang disentuh.
     * Urutan sama persis = no-op (false, tanpa renumber). Selain itu
     * renumber lama yang sama dengan move(): 010,020,... rename dua fase
     * folder + penanda .off ikut, rollback usaha terbaik bila gagal di
     * tengah. 00-update/005-freebattle tidak ada di list() jadi tidak
     * pernah ikut. Sesudah sukses folder/priority objek Mod di daftar
     * internal diperbarui; pemanggil membaca ulang list() untuk nama baru. */
    public boolean reorder(List<String> folders) throws IOException {
        List<Mod> mods = list();
        if (folders == null || folders.size() != mods.size())
            throw new IOException("urutan mod tidak lengkap");
        java.util.Map<String, Mod> byFolder = new java.util.HashMap<>();
        for (Mod m : mods) byFolder.put(m.folder, m);
        List<Mod> ordered = new ArrayList<>(mods.size());
        java.util.Set<String> seen = new java.util.HashSet<>();
        for (String folder : folders) {
            Mod m = folder == null ? null : byFolder.get(folder);
            if (m == null || !seen.add(folder))
                throw new IOException("urutan mod bukan permutasi daftar sekarang: " + folder);
            ordered.add(m);
        }
        boolean same = true;
        for (int i = 0; i < mods.size(); i++)
            if (ordered.get(i) != mods.get(i)) { same = false; break; }
        if (same) return false;
        renumber(ordered);
        for (int i = 0; i < ordered.size(); i++) {
            ordered.get(i).priority = (i + 1) * 10;
            ordered.get(i).folder = String.format(Locale.ROOT, "%03d-%s",
                    ordered.get(i).priority, ordered.get(i).slug);
        }
        return true;
    }

    private void renumber(List<Mod> ordered) throws IOException {
        int n = ordered.size();
        String tag = rand();
        String[] tmp = new String[n];
        String[] fin = new String[n];
        for (int i = 0; i < n; i++) {
            tmp[i] = ".ren-" + tag + "-" + i;
            fin[i] = String.format(Locale.ROOT, "%03d-%s", (i + 1) * 10, ordered.get(i).slug);
            if (!nameOk(fin[i])) throw new IOException("nama mod tidak valid: " + fin[i]);
        }
        /* fase 1: semua ke nama sementara (folder + penanda .off) */
        int done1 = 0;
        try {
            for (int i = 0; i < n; i++) {
                renamePair(ordered.get(i).folder, tmp[i]);
                done1++;
            }
        } catch (IOException e) {
            for (int i = done1 - 1; i >= 0; i--) {
                try { renamePair(tmp[i], ordered.get(i).folder); } catch (IOException ignored) { }
            }
            throw e;
        }
        /* fase 2: sementara ke final */
        int done2 = 0;
        try {
            for (int i = 0; i < n; i++) {
                renamePair(tmp[i], fin[i]);
                done2++;
            }
        } catch (IOException e) {
            /* rollback: final yang sudah jadi + sisa sementara kembali ke nama awal */
            for (int i = 0; i < n; i++) {
                String cur = i < done2 ? fin[i] : tmp[i];
                if (!cur.equals(ordered.get(i).folder)) {
                    try { renamePair(cur, ordered.get(i).folder); } catch (IOException ignored) { }
                }
            }
            throw e;
        }
    }

    private void renamePair(String from, String to) throws IOException {
        if (from.equals(to)) return;
        File src = new File(root, from), dst = new File(root, to);
        if (!src.isDirectory()) throw new IOException("folder mod hilang: " + from);
        if (dst.exists()) throw new IOException("tujuan sudah ada: " + to);
        if (!src.renameTo(dst)) throw new IOException("rename gagal: " + from + " -> " + to);
        File mSrc = offMarker(from), mDst = offMarker(to);
        if (mSrc.isFile() && !mSrc.renameTo(mDst)) {
            /* penanda gagal ikut: kembalikan folder supaya keadaan tidak setengah */
            dst.renameTo(src);
            throw new IOException("penanda .off gagal dipindah: " + from);
        }
    }

    public void delete(String folder) throws IOException {
        if (UPDATE_DIR.equals(folder)) throw new IOException("lapisan update tidak dihapus dari MODS");
        if (FREEBATTLE_DIR.equals(folder)) throw new IOException("overlay Free Battle tidak dihapus dari MODS");
        File dir = new File(root, folder);
        if (!dir.isDirectory()) throw new IOException("mod tidak ditemukan: " + folder);
        File trash = new File(root, ".trash-" + rand());
        if (!dir.renameTo(trash)) throw new IOException("mod tidak bisa dihapus: " + folder);
        offMarker(folder).delete();
        deleteTree(trash);   /* gagal bersih-bersih pun folder sudah tersembunyi dari runtime */
    }

    /* ---------------- impor zip ---------------- */

    public ImportResult importZip(InputStream in, String displayName) throws IOException {
        if (in == null) throw new IOException("file zip tidak bisa dibuka");
        root.mkdirs();
        if (!root.isDirectory()) throw new IOException("folder repatch tidak bisa dibuat");
        File staging = new File(root, ".importing-" + rand());
        try {
            Extracted ex = extract(in, staging);
            String slug = slugify(ex.manifestName != null ? ex.manifestName : baseName(displayName));
            if (slug.isEmpty()) slug = "mod";
            List<Mod> mods = list();
            Mod existing = null;
            for (Mod m : mods) if (m.slug.equals(slug)) existing = m;
            /* 005-freebattle tidak ada di list() tapi memakai satu slot
             * repatch runtime, jadi ikut dihitung ke batas. */
            int reserved = new File(root, FREEBATTLE_DIR).isDirectory() ? 1 : 0;
            if (existing == null && mods.size() + reserved >= MAX_MODS)
                throw new IOException("terlalu banyak mod (maksimal " + MAX_MODS + ")");
            writeStat(new File(staging, ".senran-mod.json"), ex.files, ex.bytes);
            ImportResult r = new ImportResult();
            if (existing != null) {
                /* ganti mod yang sama: prioritas + keadaan nyala/mati dipertahankan */
                r.replaced = true;
                r.wasEnabled = existing.enabled;
                File backup = new File(root, ".old-" + rand());
                if (!new File(root, existing.folder).renameTo(backup))
                    throw new IOException("mod lama tidak bisa dipindah untuk diganti");
                try {
                    if (!staging.renameTo(new File(root, existing.folder)))
                        throw new IOException("mod baru tidak bisa dipasang");
                } catch (IOException e) {
                    backup.renameTo(new File(root, existing.folder));   /* rollback */
                    throw e;
                }
                deleteTree(backup);
                r.mod = readMod(new File(root, existing.folder));
            } else {
                int prio = 10;
                for (Mod m : mods) prio = Math.max(prio, m.priority + 10);
                if (prio > 990) {   /* nomor habis: rapikan dulu lalu ambil ekor */
                    renumber(mods);
                    mods = list();
                    prio = mods.isEmpty() ? 10 : mods.get(mods.size() - 1).priority + 10;
                }
                String folder = String.format(Locale.ROOT, "%03d-%s", prio, slug);
                if (!nameOk(folder)) throw new IOException("nama mod tidak valid: " + folder);
                /* penanda .off dibuat SEBELUM folder muncul: mod baru tidak
                 * pernah terbaca nyala walau proses mati di tengah */
                File marker = offMarker(folder);
                if (!marker.createNewFile()) throw new IOException("penanda .off tidak bisa dibuat");
                if (!staging.renameTo(new File(root, folder))) {
                    marker.delete();
                    throw new IOException("mod tidak bisa dipasang");
                }
                r.mod = readMod(new File(root, folder));
            }
            return r;
        } finally {
            if (staging.exists()) deleteTree(staging);
        }
    }

    private static final class Extracted {
        int files; long bytes; String manifestName;
    }

    private Extracted extract(InputStream in, File staging) throws IOException {
        /* Pass tunggal ZipInputStream: entri ditulis ke staging dengan
         * jalur ternormalisasi; bungkus folder teratas diputuskan dari
         * daftar entri yang terlihat -- karena stream tidak bisa mundur,
         * semua entri diekstrak apa adanya dulu, lalu bungkus dilepas
         * dengan rename bila polanya cocok. */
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
                String raw = e.getName();
                String rel = normalizeEntry(raw);
                if (rel == null) continue;                    /* entri folder / kosong */
                if (!seen.add(rel.toLowerCase(Locale.ROOT)))
                    throw new IOException("entri duplikat di zip: " + raw);
                if (isCodeFile(rel))
                    throw new IOException("zip berisi file kode yang ditolak: " + raw
                            + " (mod hanya boleh mengganti file data)");
                File dst = new File(staging, rel);
                String canon = dst.getCanonicalPath();
                if (!canon.startsWith(staging.getCanonicalPath() + File.separator))
                    throw new IOException("jalur zip keluar folder mod: " + raw);
                File parent = dst.getParentFile();
                if (parent != null) parent.mkdirs();
                long fileBytes = 0;
                try (OutputStream out = new FileOutputStream(dst)) {
                    int k;
                    while ((k = zip.read(buf)) > 0) {
                        fileBytes += k; total += k;
                        if (fileBytes > MAX_FILE_BYTES)
                            throw new IOException("file di zip terlalu besar (>" + (MAX_FILE_BYTES >> 20) + " MB): " + raw);
                        if (total > MAX_TOTAL_BYTES)
                            throw new IOException("zip terlalu besar setelah diurai (>" + (MAX_TOTAL_BYTES >> 30) + " GB)");
                        out.write(buf, 0, k);
                    }
                }
                paths.add(rel);
            }
        }
        if (paths.isEmpty()) throw new IOException("zip kosong / bukan file zip yang valid");
        unwrap(staging, paths);
        /* sesudah unwrap: hitung ulang + validasi manifest + duplikat akhir */
        Extracted ex = new Extracted();
        List<String> finalPaths = new ArrayList<>();
        collect(staging, staging, finalPaths);
        Set<String> seen2 = new HashSet<>();
        for (String rel : finalPaths) {
            if (!seen2.add(rel.toLowerCase(Locale.ROOT)))
                throw new IOException("entri duplikat sesudah bungkus dilepas: " + rel);
            if (isCodeFile(rel))
                throw new IOException("zip berisi file kode yang ditolak: " + rel);
            File f = new File(staging, rel);
            ex.bytes += f.length();
            if (!rel.equals("mod.json")) ex.files++;
        }
        File manifest = new File(staging, "mod.json");
        String[] runtimePatch = null;
        if (manifest.isFile()) {
            if (manifest.length() > MAX_MANIFEST_BYTES)
                throw new IOException("mod.json terlalu besar (>" + (MAX_MANIFEST_BYTES >> 10) + " KB)");
            String[] meta = readManifestStrict(manifest);
            ex.manifestName = meta[0];
            if (meta[4] != null && characterIdOfName(meta[4]) < 0)
                throw new IOException("mod.json character tidak dikenal: " + meta[4]
                        + " (nama karakter Senran, mis. Ikaruga, atau id 0.."
                        + (CHAR_NAMES.length - 1) + ")");
            /* v120: setiap jalur context_overlay harus benar-benar ada
             * sebagai file mod di zip ini -- aturan untuk entri yang
             * tidak dioverlay mod ini tidak akan pernah aktif, jadi
             * itu kesalahan manifest, bukan aturan yang sah. */
            Set<String> have = new HashSet<>();
            for (String rel : finalPaths) have.add(rel.toLowerCase(Locale.ROOT));
            for (String[] rule : contextRulesOf(manifest)) {
                if (!have.contains(rule[1].toLowerCase(Locale.ROOT)))
                    throw new IOException("mod.json context_overlay " + rule[0] + ": file tidak ada di zip: "
                            + rule[1]);
            }
            /* v182: deklarasi runtime_patch divalidasi penuh; payload kaos
             * harus ada di zip dan format UZK1-nya utuh (size+crc32) */
            runtimePatch = runtimePatchOf(manifest);
            if (runtimePatch != null) {
                if (manifestHasKey(manifest, "state_patch"))
                    throw new IOException("mod.json runtime_patch tidak boleh gabung state_patch lama"
                            + " (mod state_patch diabaikan runtime; buat mod delta murni)");
                if (runtimePatch[1] != null) {
                    if (!have.contains(runtimePatch[1].toLowerCase(Locale.ROOT)))
                        throw new IOException("mod.json runtime_patch payload tidak ada di zip: "
                                + runtimePatch[1]);
                    validateShirtPayload(new File(staging, runtimePatch[1]));
                }
            }
        }
        if (ex.files == 0 && runtimePatch == null)
            throw new IOException("zip tidak berisi file data mod (hanya manifest?)");
        return ex;
    }

    /** Lepas bungkus: app0/... , PCSE00787/... , rePatch/PCSE00787/...,
     *  atau satu folder teratas yang berisi mod.json. Selain itu isi
     *  zip dianggap sudah seperti app0 (data/... tidak dilepas). */
    private void unwrap(File staging, List<String> paths) throws IOException {
        String prefix = null;
        for (String cand : new String[] {"app0/", "PCSE00787/", "rePatch/PCSE00787/", "repatch/PCSE00787/"}) {
            boolean all = true;
            for (String p : paths) if (!p.startsWith(cand)) { all = false; break; }
            if (all) { prefix = cand; break; }
        }
        if (prefix == null) {
            String top = null;
            boolean single = true;
            for (String p : paths) {
                int slash = p.indexOf('/');
                if (slash < 0) { single = false; break; }
                String t = p.substring(0, slash);
                if (top == null) top = t;
                else if (!top.equals(t)) { single = false; break; }
            }
            if (single && top != null && new File(staging, top + "/mod.json").isFile())
                prefix = top + "/";
        }
        if (prefix == null) return;
        File inner = new File(staging, prefix);
        File hold = new File(root, ".unwrap-" + rand());
        if (!inner.renameTo(hold)) throw new IOException("bungkus zip tidak bisa dilepas");
        /* staging sekarang hanya berisi sisa kosong bungkus: bersihkan,
         * lalu isi bungkus jadi isi staging */
        deleteTree(staging);
        if (!hold.renameTo(staging)) {
            /* rollback sebaik mungkin supaya staging tetap ada untuk finally */
            staging.mkdirs();
            throw new IOException("bungkus zip tidak bisa dipasang");
        }
    }

    private void collect(File base, File dir, List<String> out) {
        File[] kids = dir.listFiles();
        if (kids == null) return;
        for (File k : kids) {
            if (k.isDirectory()) collect(base, k, out);
            else out.add(base.toURI().relativize(k.toURI()).getPath());
        }
    }

    /** Normalisasi jalur entri; null = lewati (folder). Menolak zip-slip. */
    static String normalizeEntry(String raw) throws IOException {
        if (raw == null) throw new IOException("entri zip tanpa nama");
        String n = raw.replace('\\', '/');
        if (raw.contains("\\"))
            throw new IOException("jalur zip memakai backslash, ditolak: " + raw);
        if (n.startsWith("/") || n.matches("^[A-Za-z]:.*"))
            throw new IOException("jalur zip absolut, ditolak: " + raw);
        StringBuilder sb = new StringBuilder();
        for (String part : n.split("/")) {
            if (part.isEmpty() || part.equals(".")) continue;
            if (part.equals(".."))
                throw new IOException("jalur zip keluar folder (zip-slip), ditolak: " + raw);
            for (int i = 0; i < part.length(); i++) {
                char c = part.charAt(i);
                if (c < 0x20 || c == 0x7f)
                    throw new IOException("nama entri zip mengandung karakter kontrol: " + raw);
            }
            if (sb.length() > 0) sb.append('/');
            sb.append(part);
        }
        if (sb.length() == 0) return null;
        if (raw.endsWith("/")) return null;   /* entri folder */
        return sb.toString();
    }

    /** Sama seperti repatch_blocked: program game tidak bisa diganti mod. */
    static boolean isCodeFile(String rel) {
        String n = rel;
        while (n.startsWith("/")) n = n.substring(1);
        String low = n.toLowerCase(Locale.ROOT);
        if (low.startsWith("sce_module/") || low.equals("sce_module")) return true;
        String base = low.substring(low.lastIndexOf('/') + 1);
        if (base.startsWith("eboot.bin")) return true;
        return base.endsWith(".self") || base.endsWith(".suprx")
                || base.endsWith(".elf") || base.endsWith(".sprx");
    }

    /* ---------------- manifest mod.json ---------------- */

    /** [name, version, author, description, character] atau null bila tidak ada/rusak (untuk daftar). */
    static String[] readManifest(File f) {
        try { return readManifestStrict(f); } catch (Exception e) { return null; }
    }

    static String[] readManifestStrict(File f) throws IOException {
        if (!f.isFile()) return new String[5];
        if (f.length() > MAX_MANIFEST_BYTES) throw new IOException("mod.json terlalu besar");
        StringBuilder sb = new StringBuilder();
        try (BufferedReader r = new BufferedReader(new InputStreamReader(
                new FileInputStream(f), StandardCharsets.UTF_8))) {
            char[] buf = new char[4096]; int k;
            while ((k = r.read(buf)) > 0) sb.append(buf, 0, k);
        }
        String s = sb.toString().trim();
        if (!s.startsWith("{") || !s.endsWith("}"))
            throw new IOException("mod.json bukan objek JSON { ... }");
        return new String[] {
            jsonString(s, "name"), jsonString(s, "version"),
            jsonString(s, "author"), jsonString(s, "description"),
            jsonString(s, "character") };   /* v126 opsional */
    }

    /** Ambil nilai string satu kunci dari JSON datar; null bila tidak ada.
     *  Cukup untuk manifest mod (bukan parser JSON umum). */
    static String jsonString(String json, String key) throws IOException {
        String pat = "\"" + key + "\"";
        int i = json.indexOf(pat);
        if (i < 0) return null;
        i += pat.length();
        while (i < json.length() && Character.isWhitespace(json.charAt(i))) i++;
        if (i >= json.length() || json.charAt(i) != ':')
            throw new IOException("mod.json rusak di kunci " + key);
        i++;
        while (i < json.length() && Character.isWhitespace(json.charAt(i))) i++;
        if (i >= json.length()) throw new IOException("mod.json rusak di kunci " + key);
        if (json.startsWith("null", i)) return null;
        if (json.charAt(i) != '"')
            throw new IOException("mod.json: " + key + " harus string");
        StringBuilder sb = new StringBuilder();
        for (i++; i < json.length(); i++) {
            char c = json.charAt(i);
            if (c == '"') return sb.toString();
            if (c == '\\' && i + 1 < json.length()) {
                char e = json.charAt(++i);
                switch (e) {
                    case 'n': sb.append('\n'); break;
                    case 't': sb.append('\t'); break;
                    case 'r': sb.append('\r'); break;
                    case 'u':
                        if (i + 4 < json.length()) {
                            try { sb.append((char) Integer.parseInt(json.substring(i + 1, i + 5), 16)); i += 4; }
                            catch (NumberFormatException ex) { throw new IOException("mod.json: escape \\u rusak"); }
                        }
                        break;
                    default: sb.append(e); break;
                }
            } else sb.append(c);
            if (sb.length() > 512) throw new IOException("mod.json: " + key + " terlalu panjang");
        }
        throw new IOException("mod.json: string " + key + " tidak ditutup");
    }

    /* ---------------- v120 context_overlay ---------------- */

    static final int MAX_CONTEXT_RULES = 256;
    /* konteks yang dikenal runtime native; menambah konteks = tambah
     * di sini DAN di detektor native, jangan salah satu saja. */
    static final String[] KNOWN_CONTEXTS = {"dressing_room"};

    /** Aturan context_overlay dari mod.json: daftar [konteks, jalur, aksi].
     *  Kosong bila kunci tidak ada. Melempar IOException bila bentuknya
     *  salah / konteks atau aksi tidak dikenal / jalur tidak valid /
     *  duplikat -- impor menolaknya, game tidak pernah melihatnya. */
    static List<String[]> contextRulesOf(File manifest) throws IOException {
        List<String[]> out = new ArrayList<>();
        if (!manifest.isFile()) return out;
        if (manifest.length() > MAX_MANIFEST_BYTES)
            throw new IOException("mod.json terlalu besar");
        StringBuilder sb = new StringBuilder();
        try (BufferedReader r = new BufferedReader(new InputStreamReader(
                new FileInputStream(manifest), StandardCharsets.UTF_8))) {
            char[] buf = new char[4096]; int k;
            while ((k = r.read(buf)) > 0) sb.append(buf, 0, k);
        }
        return parseContextOverlay(sb.toString());
    }

    static List<String[]> parseContextOverlay(String json) throws IOException {
        List<String[]> out = new ArrayList<>();
        int[] cur = {0};
        /* cari kunci "context_overlay" sebagai kunci objek, bukan di
         * dalam string lain: pindai token string di kedalaman 1. */
        skipWs(json, cur);
        expect(json, cur, '{');
        while (true) {
            skipWs(json, cur);
            if (peek(json, cur) == '}') { cur[0]++; break; }
            String key = parseJsonString(json, cur);
            skipWs(json, cur); expect(json, cur, ':');
            if (!key.equals("context_overlay")) { skipJsonValue(json, cur); }
            else {
                if (!out.isEmpty())
                    throw new IOException("mod.json: context_overlay ganda");
                parseContextObject(json, cur, out);
            }
            skipWs(json, cur);
            char c = peek(json, cur);
            if (c == ',') { cur[0]++; continue; }
            if (c == '}') { cur[0]++; break; }
            throw new IOException("mod.json rusak sesudah kunci " + key);
        }
        if (out.size() > MAX_CONTEXT_RULES)
            throw new IOException("mod.json context_overlay: terlalu banyak aturan (>"
                    + MAX_CONTEXT_RULES + ")");
        Set<String> seen = new HashSet<>();
        for (String[] rule : out) {
            boolean known = false;
            for (String kc : KNOWN_CONTEXTS) if (kc.equals(rule[0])) known = true;
            if (!known)
                throw new IOException("mod.json context_overlay: konteks tidak dikenal: " + rule[0]
                        + " (yang dikenal: dressing_room)");
            if (!rule[2].equals("original"))
                throw new IOException("mod.json context_overlay " + rule[0] + " " + rule[1]
                        + ": aksi tidak dikenal: " + rule[2] + " (yang dikenal: original)");
            if (!internalPathOk(rule[1]) || isCodeFile(rule[1]))
                throw new IOException("mod.json context_overlay " + rule[0]
                        + ": jalur internal tidak valid: " + rule[1]);
            if (!seen.add(rule[0] + "\n" + rule[1].toLowerCase(Locale.ROOT)))
                throw new IOException("mod.json context_overlay " + rule[0]
                        + ": jalur duplikat: " + rule[1]);
        }
        return out;
    }

    private static void parseContextObject(String json, int[] cur, List<String[]> out)
            throws IOException {
        skipWs(json, cur); expect(json, cur, '{');
        while (true) {
            skipWs(json, cur);
            if (peek(json, cur) == '}') { cur[0]++; return; }
            String context = parseJsonString(json, cur);
            skipWs(json, cur); expect(json, cur, ':');
            skipWs(json, cur); expect(json, cur, '{');
            while (true) {
                skipWs(json, cur);
                if (peek(json, cur) == '}') { cur[0]++; break; }
                String path = parseJsonString(json, cur);
                skipWs(json, cur); expect(json, cur, ':');
                skipWs(json, cur);
                String action = parseJsonString(json, cur);
                out.add(new String[] {context, path, action});
                skipWs(json, cur);
                char c = peek(json, cur);
                if (c == ',') { cur[0]++; continue; }
                if (c == '}') { cur[0]++; break; }
                throw new IOException("mod.json context_overlay rusak di " + context);
            }
            skipWs(json, cur);
            char c = peek(json, cur);
            if (c == ',') { cur[0]++; continue; }
            if (c == '}') { cur[0]++; return; }
            throw new IOException("mod.json context_overlay rusak");
        }
    }

    /** Jalur internal Chunk yang sah (sama seperti repatch_internal_ok native). */
    static boolean internalPathOk(String p) {
        if (p == null || p.isEmpty() || p.length() >= 512) return false;
        if (p.startsWith("/") || p.contains("\\") || p.contains(":")) return false;
        for (String part : p.split("/", -1))
            if (part.isEmpty() || part.equals(".") || part.equals("..")) return false;
        return true;
    }

    private static void skipWs(String s, int[] cur) {
        while (cur[0] < s.length() && Character.isWhitespace(s.charAt(cur[0]))) cur[0]++;
    }
    private static char peek(String s, int[] cur) throws IOException {
        if (cur[0] >= s.length()) throw new IOException("mod.json berakhir tiba-tiba");
        return s.charAt(cur[0]);
    }
    private static void expect(String s, int[] cur, char c) throws IOException {
        if (peek(s, cur) != c)
            throw new IOException("mod.json rusak: diharapkan '" + c + "'");
        cur[0]++;
    }
    private static String parseJsonString(String s, int[] cur) throws IOException {
        expect(s, cur, '"');
        StringBuilder sb = new StringBuilder();
        while (cur[0] < s.length()) {
            char c = s.charAt(cur[0]++);
            if (c == '"') return sb.toString();
            if (c == '\\' && cur[0] < s.length()) {
                char e = s.charAt(cur[0]++);
                switch (e) {
                    case 'n': sb.append('\n'); break;
                    case 't': sb.append('\t'); break;
                    case 'r': sb.append('\r'); break;
                    case 'u':
                        if (cur[0] + 4 <= s.length()) {
                            try {
                                sb.append((char) Integer.parseInt(s.substring(cur[0], cur[0] + 4), 16));
                                cur[0] += 4;
                            } catch (NumberFormatException ex) {
                                throw new IOException("mod.json: escape \\u rusak");
                            }
                        } else throw new IOException("mod.json: escape \\u rusak");
                        break;
                    default: sb.append(e); break;
                }
            } else sb.append(c);
            if (sb.length() > 512) throw new IOException("mod.json: string terlalu panjang");
        }
        throw new IOException("mod.json: string tidak ditutup");
    }
    /** Lewati satu nilai JSON apa pun (string/angka/bool/null/objek/array). */
    private static void skipJsonValue(String s, int[] cur) throws IOException {
        skipWs(s, cur);
        char c = peek(s, cur);
        if (c == '"') { parseJsonString(s, cur); return; }
        if (c == '{' || c == '[') {
            char open = c, close = c == '{' ? '}' : ']';
            int depth = 0;
            while (cur[0] < s.length()) {
                char ch = s.charAt(cur[0]);
                if (ch == '"') { parseJsonString(s, cur); continue; }
                cur[0]++;
                if (ch == open) depth++;
                else if (ch == close && --depth == 0) return;
            }
            throw new IOException("mod.json: nilai tidak ditutup");
        }
        while (cur[0] < s.length() && ",}] \t\r\n".indexOf(s.charAt(cur[0])) < 0) cur[0]++;
    }

    /* ---------------- v182 runtime_patch (delta mod kecil) ---------------- */

    static final String[] KNOWN_RUNTIME_PATCH = {"uzaki_shirt", "break_off"};

    /** Deklarasi runtime_patch dari mod.json: [kind, payload] (payload null
     *  untuk break_off), atau null bila kunci tidak ada. Melempar IOException
     *  bila bentuk/kind/payload salah -- impor menolaknya, game tidak pernah
     *  melihatnya. Cermin repatch_rt_declaration di repatch.h. */
    static String[] runtimePatchOf(File manifest) throws IOException {
        if (!manifest.isFile()) return null;
        if (manifest.length() > MAX_MANIFEST_BYTES)
            throw new IOException("mod.json terlalu besar");
        StringBuilder sb = new StringBuilder();
        try (BufferedReader r = new BufferedReader(new InputStreamReader(
                new FileInputStream(manifest), StandardCharsets.UTF_8))) {
            char[] buf = new char[4096]; int k;
            while ((k = r.read(buf)) > 0) sb.append(buf, 0, k);
        }
        return parseRuntimePatch(sb.toString());
    }

    static String[] parseRuntimePatch(String json) throws IOException {
        String kind = null, payload = null;
        boolean seen = false;
        int[] cur = {0};
        skipWs(json, cur);
        expect(json, cur, '{');
        while (true) {
            skipWs(json, cur);
            if (peek(json, cur) == '}') { cur[0]++; break; }
            String key = parseJsonString(json, cur);
            skipWs(json, cur); expect(json, cur, ':');
            if (!key.equals("runtime_patch")) { skipJsonValue(json, cur); }
            else {
                if (seen) throw new IOException("mod.json: runtime_patch ganda");
                seen = true;
                skipWs(json, cur); expect(json, cur, '{');
                while (true) {
                    skipWs(json, cur);
                    if (peek(json, cur) == '}') { cur[0]++; break; }
                    String k = parseJsonString(json, cur);
                    skipWs(json, cur); expect(json, cur, ':');
                    skipWs(json, cur);
                    String v = parseJsonString(json, cur);
                    if (k.equals("kind")) {
                        if (kind != null) throw new IOException("mod.json runtime_patch: kind ganda");
                        kind = v;
                    } else if (k.equals("payload")) {
                        if (payload != null) throw new IOException("mod.json runtime_patch: payload ganda");
                        payload = v;
                    } else {
                        throw new IOException("mod.json runtime_patch: kunci tidak dikenal: " + k
                                + " (yang dikenal: kind, payload)");
                    }
                    skipWs(json, cur);
                    char c = peek(json, cur);
                    if (c == ',') { cur[0]++; continue; }
                    if (c == '}') { cur[0]++; break; }
                    throw new IOException("mod.json runtime_patch rusak");
                }
            }
            skipWs(json, cur);
            char c = peek(json, cur);
            if (c == ',') { cur[0]++; continue; }
            if (c == '}') { cur[0]++; break; }
            throw new IOException("mod.json rusak sesudah kunci " + key);
        }
        if (!seen) return null;
        boolean known = false;
        for (String kk : KNOWN_RUNTIME_PATCH) if (kk.equals(kind)) known = true;
        if (!known)
            throw new IOException("mod.json runtime_patch: kind tidak dikenal: " + kind
                    + " (yang dikenal: uzaki_shirt, break_off)");
        if (kind.equals("uzaki_shirt")) {
            if (payload == null || !internalPathOk(payload) || isCodeFile(payload))
                throw new IOException("mod.json runtime_patch uzaki_shirt: payload wajib jalur"
                        + " internal yang sah, mis. runtime_patch/uzaki_textures.bin");
        } else if (payload != null) {
            throw new IOException("mod.json runtime_patch break_off: payload tidak dipakai,"
                    + " hapus dari mod.json");
        }
        return new String[] {kind, payload};
    }

    /** Ada kunci top-level ini di mod.json? (pindai token kedalaman 1) */
    static boolean manifestHasKey(File manifest, String want) throws IOException {
        if (!manifest.isFile()) return false;
        StringBuilder sb = new StringBuilder();
        try (BufferedReader r = new BufferedReader(new InputStreamReader(
                new FileInputStream(manifest), StandardCharsets.UTF_8))) {
            char[] buf = new char[4096]; int k;
            while ((k = r.read(buf)) > 0) sb.append(buf, 0, k);
        }
        String json = sb.toString();
        int[] cur = {0};
        skipWs(json, cur);
        expect(json, cur, '{');
        while (true) {
            skipWs(json, cur);
            if (peek(json, cur) == '}') return false;
            String key = parseJsonString(json, cur);
            skipWs(json, cur); expect(json, cur, ':');
            if (key.equals(want)) return true;
            skipJsonValue(json, cur);
            skipWs(json, cur);
            char c = peek(json, cur);
            if (c == ',') { cur[0]++; continue; }
            return false;
        }
    }

    /** Payload tekstur kaos: "UZK1" + 4x(u32 size, u32 crc32) + 4 blob BC
     *  (H clothes, H outline, L clothes, L outline). Cermin rt_payload_blob. */
    static void validateShirtPayload(File f) throws IOException {
        if (!f.isFile() || f.length() < 36 || f.length() > (1 << 20))
            throw new IOException("payload kaos tidak ada / ukuran tidak sah: " + f.getName());
        byte[] b = new byte[(int) f.length()];
        try (InputStream in = new FileInputStream(f)) {
            int off = 0, k;
            while (off < b.length && (k = in.read(b, off, b.length - off)) > 0) off += k;
            if (off != b.length) throw new IOException("payload kaos tidak terbaca utuh");
        }
        if (b[0] != 'U' || b[1] != 'Z' || b[2] != 'K' || b[3] != '1')
            throw new IOException("payload kaos bukan format UZK1");
        int pos = 36;
        for (int i = 0; i < 4; i++) {
            long size = u32le(b, 4 + 8 * i), crc = u32le(b, 8 + 8 * i);
            if (size <= 0 || size > (512 << 10) || pos + size > b.length)
                throw new IOException("payload kaos: ukuran blob " + i + " tidak sah");
            java.util.zip.CRC32 c = new java.util.zip.CRC32();
            c.update(b, pos, (int) size);
            if (c.getValue() != crc)
                throw new IOException("payload kaos: crc32 blob " + i + " tidak cocok (file rusak)");
            pos += (int) size;
        }
        if (pos != b.length)
            throw new IOException("payload kaos: ada byte sisa di akhir file");
    }

    private static long u32le(byte[] b, int off) {
        return (b[off] & 0xFFL) | ((b[off + 1] & 0xFFL) << 8)
                | ((b[off + 2] & 0xFFL) << 16) | ((b[off + 3] & 0xFFL) << 24);
    }

    /* ---------------- statistik + util ---------------- */

    private void writeStat(File f, int files, long bytes) {
        try (OutputStream out = new FileOutputStream(f)) {
            out.write(("{\"files\":" + files + ",\"bytes\":" + bytes + "}")
                    .getBytes(StandardCharsets.UTF_8));
        } catch (IOException ignored) { }
    }

    private long[] readStat(File f) {
        try {
            if (!f.isFile() || f.length() > 4096) return null;
            byte[] b = new byte[(int) f.length()];
            try (InputStream in = new FileInputStream(f)) {
                int off = 0, k;
                while (off < b.length && (k = in.read(b, off, b.length - off)) > 0) off += k;
            }
            String s = new String(b, StandardCharsets.UTF_8);
            long files = jsonLong(s, "files"), bytes = jsonLong(s, "bytes");
            return files >= 0 && bytes >= 0 ? new long[] {files, bytes} : null;
        } catch (Exception e) { return null; }
    }

    private static long jsonLong(String json, String key) {
        int i = json.indexOf("\"" + key + "\"");
        if (i < 0) return -1;
        i = json.indexOf(':', i);
        if (i < 0) return -1;
        StringBuilder sb = new StringBuilder();
        for (i++; i < json.length(); i++) {
            char c = json.charAt(i);
            if (Character.isDigit(c)) sb.append(c);
            else if (sb.length() > 0) break;
        }
        try { return sb.length() == 0 ? -1 : Long.parseLong(sb.toString()); }
        catch (NumberFormatException e) { return -1; }
    }

    private void walkStat(File dir, long[] acc, int cap) {
        File[] kids = dir.listFiles();
        if (kids == null || acc[0] > cap) return;
        for (File k : kids) {
            if (k.isDirectory()) walkStat(k, acc, cap);
            else if (!k.getName().equals("mod.json") && !k.getName().equals(".senran-mod.json")) {
                acc[0]++; acc[1] += k.length();
            }
        }
    }

    static String baseName(String displayName) {
        if (displayName == null) return "mod";
        String n = displayName.replace('\\', '/');
        n = n.substring(n.lastIndexOf('/') + 1);
        if (n.toLowerCase(Locale.ROOT).endsWith(".zip")) n = n.substring(0, n.length() - 4);
        return n;
    }

    static String slugify(String name) {
        if (name == null) return "";
        String s = name.toLowerCase(Locale.ROOT)
                .replaceAll("[^a-z0-9]+", "-")
                .replaceAll("^-+|-+$", "");
        if (s.length() > 48) s = s.substring(0, 48).replaceAll("-+$", "");
        if (s.equals(UPDATE_DIR) || s.equals("00")) s = s + "-mod";
        return s;
    }

    static void deleteTree(File f) {
        if (f == null || !f.exists()) return;
        if (f.isDirectory()) {
            File[] kids = f.listFiles();
            if (kids != null) for (File k : kids) deleteTree(k);
        }
        f.delete();
    }

    private static final Random RNG = new Random();
    private static String rand() {
        return Long.toHexString(System.nanoTime()) + Integer.toHexString(RNG.nextInt(0xffff));
    }
}
