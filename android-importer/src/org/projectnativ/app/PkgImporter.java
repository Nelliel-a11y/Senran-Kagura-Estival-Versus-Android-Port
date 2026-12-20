package org.projectnativ.app;

/* Importer PKG PS Vita -> pohon app0 terdekripsi, ditulis baru untuk APK ini
 * berdasarkan format yang didokumentasikan pipeline open-source nativ-SP
 * (decrypt/vitadecrypt: pkg.py, pfs.py, rif.py, sfo.py, sce_self.py;
 * Project Nativ / nativ-SP, GPL-2.0-or-later). Tidak ada kode APK J-Stars
 * yang disalin.
 *
 * Alur, streaming per sektor 32 KiB agar RAM aman untuk PKG 3,3 GB:
 *   PKG (AES-128-CTR) -> entri sce_pfs/files.db + unicv.db
 *   -> tiap file PFS: verifikasi ICV HMAC-SHA1 per sektor, dekripsi
 *      AES-128-CBC-CTS per sektor, tulis langsung ke app0 tujuan
 *   -> file SELF (magic SCE) didekripsi menjadi <nama>.elf di sebelahnya
 *   -> game.json ditulis seperti pipeline desktop.
 * Tidak ada pohon temp terenkripsi: satu-satunya salinan besar adalah
 * hasil app0 itu sendiri. */

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.zip.InflaterInputStream;

import javax.crypto.Cipher;
import javax.crypto.Mac;
import javax.crypto.spec.IvParameterSpec;
import javax.crypto.spec.SecretKeySpec;

final class PkgImporter {
    private PkgImporter() {}

    /** Sumber PKG dengan akses acak (file lokal di host test, SAF di Android). */
    interface Source {
        long length() throws IOException;
        /** Baca tepat len byte mulai offset; lempar IOException bila kurang. */
        void readFully(long offset, byte[] buf, int off, int len) throws IOException;
    }

    interface Progress {
        void onProgress(long doneBytes, long totalBytes, String stage);
    }

    static final class ImportException extends Exception {
        ImportException(String message) { super(message); }
    }

    static final class Result {
        String titleId, title, version, contentId, category, addon;
        int filesWritten, dirsCreated, selfsDecrypted, filesSkipped;
        long plainBytes;
    }

    /* v48: BASE = game v1.00 (eboot-nya yang direcompile jadi libmain).
     * UPDATE (kategori gp) dan DLC (kategori ac) memakai work.bin mereka
     * sendiri. Eboot/modul update TIDAK bisa jalan: kode native APK ini
     * hasil recompile eboot base, jadi file kode update dilewati dan hanya
     * file datanya yang dipasang sebagai overlay repatch (bisa dimatikan).
     * DLC dipasang ke addcont0/<addon> seperti di konsol. */
    enum Kind { BASE, UPDATE, DLC }

    private static boolean updateCodePath(String path) {
        String lower = path.toLowerCase(java.util.Locale.ROOT);
        if (lower.startsWith("sce_module/") || lower.startsWith("sce_sys/")) return true;
        String base = lower.substring(lower.lastIndexOf('/') + 1);
        return base.startsWith("eboot.bin") || base.endsWith(".self") || base.endsWith(".suprx")
                || base.endsWith(".elf") || base.endsWith(".sprx");
    }

    // Target terkunci APK ini: satu game, satu versi (cocok dengan libmain hasil recompile).
    static final String EXPECT_TITLE_ID = "PCSE00787";
    static final String EXPECT_VERSION = "1.00";
    static final String EXPECT_EBOOT_ELF_SHA256 =
            "012d3906eab67a9307485b21ce80281d4fdad6c4ffa9a8d2b752632f5c469387";

    private static final int SECTOR = 0x8000;
    private static final int PAGE = 0x400;

    // Konstanta PFS (pfs.py: psvpfsparser PfsKeys.cpp / F00DNativeKeyEncryptor.cpp).
    private static final byte[] HMAC_KEY0 = VitaKeys.hex("E462258B1F3121560745DB62B1436723D2BF80FE");
    private static final byte[] HMAC_KEY1 = VitaKeys.hex("AFE656BB3C17256A3C809F6E9BF19FDD5A388543");
    private static final byte[] IV0 = VitaKeys.hex("74D20CC39881C213EE770B1010E4BEA7");
    private static final byte[] CONTRACT_KEY0 = VitaKeys.hex("E12213B48016B0E99AB81F8EC02AD4A2");

    // ------------------------------------------------------------------ util

    private static int u32be(byte[] b, int o) {
        return ((b[o] & 0xFF) << 24) | ((b[o + 1] & 0xFF) << 16) | ((b[o + 2] & 0xFF) << 8) | (b[o + 3] & 0xFF);
    }

    private static long u64be(byte[] b, int o) {
        return ((long) u32be(b, o) << 32) | (u32be(b, o + 4) & 0xFFFFFFFFL);
    }

    private static int u16le(byte[] b, int o) {
        return (b[o] & 0xFF) | ((b[o + 1] & 0xFF) << 8);
    }

    private static int u32le(byte[] b, int o) {
        return (b[o] & 0xFF) | ((b[o + 1] & 0xFF) << 8) | ((b[o + 2] & 0xFF) << 16) | ((b[o + 3] & 0xFF) << 24);
    }

    private static long u64le(byte[] b, int o) {
        return (u32le(b, o) & 0xFFFFFFFFL) | ((long) u32le(b, o + 4) << 32);
    }

    private static String cstr(byte[] b, int o, int len) {
        int end = o;
        while (end < o + len && b[end] != 0) end++;
        return new String(b, o, end - o, StandardCharsets.UTF_8);
    }

    private static Cipher aes(String mode, byte[] key, byte[] iv) throws Exception {
        Cipher c = Cipher.getInstance("AES/" + mode + "/NoPadding");
        if (iv == null) c.init(Cipher.ENCRYPT_MODE, new SecretKeySpec(key, "AES"));
        else c.init(Cipher.DECRYPT_MODE, new SecretKeySpec(key, "AES"), new IvParameterSpec(iv));
        return c;
    }

    private static byte[] aesEcb(byte[] key, byte[] data, boolean encrypt) throws Exception {
        Cipher c = Cipher.getInstance("AES/ECB/NoPadding");
        c.init(encrypt ? Cipher.ENCRYPT_MODE : Cipher.DECRYPT_MODE, new SecretKeySpec(key, "AES"));
        return c.doFinal(data);
    }

    private static byte[] hmacSha1(byte[] key, byte[]... parts) throws Exception {
        Mac mac = Mac.getInstance("HmacSHA1");
        mac.init(new SecretKeySpec(key, "HmacSHA1"));
        for (byte[] p : parts) mac.update(p);
        return mac.doFinal();
    }

    private static byte[] le32(int v) {
        return new byte[] {(byte) v, (byte) (v >> 8), (byte) (v >> 16), (byte) (v >> 24)};
    }

    // ------------------------------------------------------------------ PKG

    private static final class PkgEntry {
        long dataOffset; // relatif terhadap data_offset PKG
        long dataSize;
        int type;
    }

    private static final class Pkg {
        Source src;
        byte[] mainKey, iv;
        long dataOffset;
        String titleId, title, version, category, contentId;
        Map<String, PkgEntry> entries = new HashMap<>();

        /** Dekripsi CTR potongan entri: counter = iv + (entryOffset+pos)/16 (offset selalu sejajar 16). */
        byte[] ctrRead(PkgEntry e, long pos, int len) throws Exception {
            byte[] buf = new byte[len];
            src.readFully(dataOffset + e.dataOffset + pos, buf, 0, len);
            byte[] counter = iv.clone();
            long add = (e.dataOffset + pos) / 16;
            for (int i = 15; i >= 0 && add != 0; i--) {
                long v = (counter[i] & 0xFFL) + (add & 0xFF);
                counter[i] = (byte) v;
                add = (add >>> 8) + (v >>> 8);
            }
            return aes("CTR", mainKey, counter).doFinal(buf);
        }
    }

    private static Map<String, String> parseSfo(byte[] data) throws ImportException {
        if (data.length < 20 || u32le(data, 0) != 0x46535000)
            throw new ImportException("param.sfo di dalam PKG tidak valid.");
        int keyStart = u32le(data, 8), dataStart = u32le(data, 12), n = u32le(data, 16);
        Map<String, String> out = new HashMap<>();
        int[] keyOffsets = new int[n + 1];
        for (int i = 0; i < n; i++) keyOffsets[i] = u16le(data, 20 + i * 16);
        keyOffsets[n] = dataStart - keyStart;
        for (int i = 0; i < n; i++) {
            int o = 20 + i * 16;
            int fmt = u16le(data, o + 2), len = u32le(data, o + 4), off = u32le(data, o + 12);
            String key = cstr(data, keyStart + keyOffsets[i], keyOffsets[i + 1] - keyOffsets[i]);
            if (fmt == 0x0404) {
                out.put(key, String.valueOf(u32le(data, dataStart + off)));
            } else {
                String v = new String(data, dataStart + off, len, StandardCharsets.UTF_8);
                if (v.endsWith("\0")) v = v.substring(0, v.length() - 1);
                out.put(key, v);
            }
        }
        return out;
    }

    private static Pkg openPkg(Source src) throws Exception {
        long size = src.length();
        if (size < 0x100) throw new ImportException("File PKG terlalu kecil, bukan PKG PS Vita.");
        byte[] head = new byte[0x100];
        src.readFully(0, head, 0, head.length);
        if (u32be(head, 0) != 0x7F504B47)
            throw new ImportException("File yang dipilih bukan PKG PS Vita (magic tidak cocok).");
        int infoOffset = u32be(head, 8), infoCount = u32be(head, 12);
        long fileCount = u32be(head, 20) & 0xFFFFFFFFL;
        long totalSize = u64be(head, 24), dataOffset = u64be(head, 32);
        if (size < totalSize)
            throw new ImportException("PKG terpotong: ukuran file lebih kecil dari yang dicatat header-nya.");
        if (u32be(head, 0xC0) != 0x7F657874)
            throw new ImportException("Header tambahan PKG tidak valid.");
        int keyRev = u32be(head, 0xC0 + 36) & 7;
        byte[] pkgKey = VitaKeys.pkgKey(keyRev);
        if (pkgKey == null)
            throw new ImportException("Revisi kunci PKG " + keyRev + " tidak dikenal.");

        Pkg pkg = new Pkg();
        pkg.src = src;
        pkg.dataOffset = dataOffset;
        pkg.iv = Arrays.copyOfRange(head, 0x70, 0x80);
        pkg.mainKey = aesEcb(pkgKey, pkg.iv, true);
        pkg.contentId = cstr(head, 0x30, 48);

        int contentType = 0, sfoOffset = 0, sfoSize = 0;
        long itemsOffset = 0;
        int off = infoOffset;
        byte[] block = new byte[16];
        for (int i = 0; i < infoCount; i++) {
            src.readFully(off, block, 0, 16);
            int btype = u32be(block, 0), bsize = u32be(block, 4);
            if (btype == 2) contentType = u32be(block, 8);
            else if (btype == 13) itemsOffset = u32be(block, 8) & 0xFFFFFFFFL;
            else if (btype == 14) { sfoOffset = u32be(block, 8); sfoSize = u32be(block, 12); }
            off += 8 + bsize;
        }
        if (contentType != 0x15)
            throw new ImportException("PKG ini bukan game dasar (content type 0x"
                    + Integer.toHexString(contentType) + "); patch/DLC tidak diterima importer ini.");
        if (sfoSize <= 0 || sfoSize > (1 << 20))
            throw new ImportException("param.sfo tertanam di PKG tidak ditemukan.");
        byte[] sfoBytes = new byte[sfoSize];
        src.readFully(sfoOffset, sfoBytes, 0, sfoSize);
        Map<String, String> sfo = parseSfo(sfoBytes);
        pkg.titleId = sfo.getOrDefault("TITLE_ID", "");
        pkg.title = sfo.getOrDefault("TITLE", "").replace("\n", " ").trim();
        pkg.category = sfo.getOrDefault("CATEGORY", "");
        String ver = sfo.getOrDefault("APP_VER", "");
        pkg.version = ver.startsWith("0") ? ver.substring(1) : ver;
        if (pkg.contentId.isEmpty()) pkg.contentId = sfo.getOrDefault("CONTENT_ID", "");

        if (fileCount <= 0 || fileCount > 100000)
            throw new ImportException("Jumlah file di PKG tidak masuk akal.");
        byte[] table = new byte[(int) fileCount * 32];
        src.readFully(dataOffset + itemsOffset, table, 0, table.length);
        // Tabel file terenkripsi CTR mulai blok itemsOffset/16.
        PkgEntry tableEntry = new PkgEntry();
        tableEntry.dataOffset = itemsOffset;
        table = pkg.ctrRead(tableEntry, 0, table.length);
        for (int i = 0; i < fileCount; i++) {
            int o = i * 32;
            long nameOff = u32be(table, o) & 0xFFFFFFFFL;
            int nameSize = u32be(table, o + 4);
            PkgEntry e = new PkgEntry();
            e.dataOffset = u64be(table, o + 8);
            e.dataSize = u64be(table, o + 16);
            e.type = u32be(table, o + 24);
            if (nameSize <= 0 || nameSize > 1024 || (nameOff & 15) != 0 || (e.dataOffset & 15) != 0
                    || dataOffset + nameOff + nameSize > size
                    || dataOffset + e.dataOffset + e.dataSize > size)
                throw new ImportException("Entri file PKG ke-" + i + " rusak atau PKG salah kunci.");
            PkgEntry nameEntry = new PkgEntry();
            nameEntry.dataOffset = nameOff;
            String name = new String(pkg.ctrRead(nameEntry, 0, nameSize), StandardCharsets.UTF_8);
            if (name.isEmpty() || name.startsWith("/") || name.contains(".."))
                throw new ImportException("Nama file di PKG tidak aman: " + name);
            pkg.entries.put(name, e);
        }
        return pkg;
    }

    // ------------------------------------------------------------------ RIF

    private static final class Rif {
        String contentId;
        byte[] klicensee;
    }

    private static Rif parseRif(byte[] data) throws ImportException {
        if (data.length == 1024) data = Arrays.copyOf(data, 512);
        if (data.length != 512)
            throw new ImportException("work.bin harus 512 byte (file yang dipilih " + data.length + " byte).");
        Rif rif = new Rif();
        rif.contentId = cstr(data, 16, 48);
        rif.klicensee = Arrays.copyOfRange(data, 80, 96);
        return rif;
    }

    // ------------------------------------------------------------------ PFS

    private static byte[] f00dUnwrap(byte[] key16) throws Exception {
        return aesEcb(CONTRACT_KEY0, key16, false);
    }

    /** AES-128-CBC ciphertext stealing (ekor <16 byte di-XOR mask ECB dari blok terakhir). */
    private static byte[] cbcCts(byte[] drvKey, byte[] iv, byte[] data, boolean encrypt) throws Exception {
        int sizeBlock = data.length & ~15, tail = data.length & 15;
        byte[] out = new byte[data.length];
        byte[] chainIv = iv;
        if (sizeBlock > 0) {
            Cipher c = Cipher.getInstance("AES/CBC/NoPadding");
            c.init(encrypt ? Cipher.ENCRYPT_MODE : Cipher.DECRYPT_MODE,
                    new SecretKeySpec(drvKey, "AES"), new IvParameterSpec(chainIv));
            byte[] block = c.doFinal(data, 0, sizeBlock);
            System.arraycopy(block, 0, out, 0, sizeBlock);
            chainIv = encrypt
                    ? Arrays.copyOfRange(block, sizeBlock - 16, sizeBlock)
                    : Arrays.copyOfRange(data, sizeBlock - 16, sizeBlock);
        }
        if (tail > 0) {
            byte[] mask = aesEcb(drvKey, chainIv, true);
            for (int i = 0; i < tail; i++) out[sizeBlock + i] = (byte) (data[sizeBlock + i] ^ mask[i]);
        }
        return out;
    }

    private static byte[] deriveSecret(byte[] klicensee, int filesSalt, int icvSalt) throws Exception {
        byte[] msg = filesSalt == 0
                ? le32(icvSalt)
                : new byte[] {(byte) filesSalt, (byte) (filesSalt >> 8), (byte) (filesSalt >> 16),
                        (byte) (filesSalt >> 24), (byte) icvSalt, (byte) (icvSalt >> 8),
                        (byte) (icvSalt >> 16), (byte) (icvSalt >> 24)};
        byte[] combo = hmacSha1(HMAC_KEY1, msg);
        return cbcCts(f00dUnwrap(klicensee), IV0, combo, true);
    }

    private static final class PfsFile {
        String path;
        int type;
        long size;
    }

    private static final class FilesDb {
        int version, filesSalt;
        List<PfsFile> files = new ArrayList<>();
        List<String> dirs = new ArrayList<>();
    }

    private static byte[] nodeIcv(byte[] secret, int version, byte[] page) throws Exception {
        if (version == 5) {
            return hmacSha1(secret, Arrays.copyOfRange(page, 4, PAGE));
        }
        int btype = u32le(page, 4), nFiles = u32le(page, 8);
        int nEntries = nFiles + (btype > 0 ? 1 : 0);
        byte[] icv = new byte[20];
        for (int i = 0; i < nEntries; i++)
            icv = hmacSha1(secret, icv, Arrays.copyOfRange(page, 824 + i * 20, 824 + (i + 1) * 20));
        return icv;
    }

    private static FilesDb parseFilesDb(byte[] data, byte[] klicensee) throws Exception {
        if (data.length < PAGE || !"SCENGPFS".equals(new String(data, 0, 8, StandardCharsets.US_ASCII)))
            throw new ImportException("sce_pfs/files.db tidak valid.");
        int version = u32le(data, 8), imageSpec = u16le(data, 12), keyId = u16le(data, 14);
        int pageSize = u32le(data, 16), btOrder = u32le(data, 20);
        int rootPage = u32le(data, 24), filesSalt = u32le(data, 28);
        long tailSize = u64le(data, 40);
        byte[] rootIcv = Arrays.copyOfRange(data, 56, 76);
        byte[] headerIcv = Arrays.copyOfRange(data, 76, 96);
        if (version < 3 || version > 5 || (imageSpec != 1 && imageSpec != 4) || keyId != 0
                || pageSize != PAGE || btOrder != 0xA || tailSize != data.length - PAGE)
            throw new ImportException("Format files.db tidak didukung importer ini.");
        byte[] secret = deriveSecret(klicensee, filesSalt, 0);
        byte[] buf = Arrays.copyOf(data, 0x160);
        Arrays.fill(buf, 76, 352, (byte) 0);
        if (!MessageDigest.isEqual(hmacSha1(secret, buf), headerIcv))
            throw new ImportException("work.bin tidak cocok dengan PKG ini (tanda tangan files.db gagal).");

        // Blok-blok B-tree; verifikasi hash tree seperti pfs.py.
        Map<Integer, byte[]> pages = new HashMap<>();
        Map<Integer, Integer> parentOf = new HashMap<>();
        Set<Integer> parents = new HashSet<>();
        for (int pos = PAGE; pos < data.length; pos += PAGE) {
            byte[] page = Arrays.copyOfRange(data, pos, pos + PAGE);
            int parent = u32le(page, 0), btype = u32le(page, 4), nFiles = u32le(page, 8);
            if ((btype != 0 && btype != 1) || nFiles > 9)
                throw new ImportException("files.db rusak (blok tidak valid).");
            int pageNum = (pos - PAGE) / PAGE;
            pages.put(pageNum, page);
            parentOf.put(pageNum, parent);
            parents.add(parent);
        }
        if (!pages.containsKey(rootPage))
            throw new ImportException("files.db rusak (halaman root hilang).");
        if (!MessageDigest.isEqual(nodeIcv(secret, version, pages.get(rootPage)), rootIcv))
            throw new ImportException("work.bin tidak cocok dengan PKG ini (root ICV files.db gagal).");
        for (Map.Entry<Integer, byte[]> e : pages.entrySet()) {
            if (e.getKey() == rootPage) continue;
            byte[] parent = pages.get(parentOf.get(e.getKey()));
            if (parent == null) throw new ImportException("files.db rusak (induk blok hilang).");
            int nSlots = u32le(parent, 8) + (u32le(parent, 4) > 0 ? 1 : 0);
            byte[] icv = nodeIcv(secret, version, e.getValue());
            boolean found = false;
            for (int i = 0; i < nSlots; i++)
                if (MessageDigest.isEqual(icv, Arrays.copyOfRange(parent, 824 + i * 20, 824 + (i + 1) * 20)))
                    found = true;
            if (!found)
                throw new ImportException("files.db gagal verifikasi hash tree (dump rusak atau work.bin salah).");
        }

        // Ratakan entri dari blok daun saja.
        Map<Integer, Object[]> flat = new HashMap<>(); // idx -> {parentIdx, name, type, size}
        for (Map.Entry<Integer, byte[]> e : pages.entrySet()) {
            if (parents.contains(e.getKey())) continue;
            byte[] page = e.getValue();
            int nFiles = u32le(page, 8);
            for (int i = 0; i < nFiles; i++) {
                int parentIdx = u32le(page, 16 + i * 72);
                String name = cstr(page, 16 + i * 72 + 4, 68);
                int infoOff = 664 + i * 16;
                int idx = u32le(page, infoOff), type = u16le(page, infoOff + 4);
                long fsize = u32le(page, infoOff + 8) & 0xFFFFFFFFL;
                if (idx == 0xFFFFFFFF) continue;
                flat.put(idx, new Object[] {parentIdx, name, type, fsize});
            }
        }
        FilesDb db = new FilesDb();
        db.version = version;
        db.filesSalt = filesSalt;
        for (Map.Entry<Integer, Object[]> e : flat.entrySet()) {
            // Susun path dari rantai parent_idx (0 = root).
            List<String> parts = new ArrayList<>();
            int cur = e.getKey();
            Set<Integer> seen = new HashSet<>();
            while (cur != 0) {
                if (!seen.add(cur) || !flat.containsKey(cur))
                    throw new ImportException("files.db rusak (rantai folder tidak valid).");
                Object[] row = flat.get(cur);
                parts.add(0, (String) row[1]);
                cur = (Integer) row[0];
            }
            String path = String.join("/", parts);
            int type = (Integer) e.getValue()[2];
            if (type == 0x8000 || type == 0x8006 || type == 0x9004) {
                db.dirs.add(path);
            } else {
                PfsFile f = new PfsFile();
                f.path = path;
                f.type = type;
                f.size = (Long) e.getValue()[3];
                db.files.add(f);
            }
        }
        return db;
    }

    private static final class UnicvTable {
        int icvSalt, version, numSectors;
        byte[] dbseed;
        List<byte[]> signatures = new ArrayList<>();
    }

    private static List<UnicvTable> parseUnicvDb(byte[] data) throws ImportException {
        if (data.length < PAGE || !"SCEIRODB".equals(new String(data, 0, 8, StandardCharsets.US_ASCII)))
            throw new ImportException("sce_pfs/unicv.db tidak valid.");
        long dataSize = u64le(data, 24);
        if (data.length != dataSize + PAGE)
            throw new ImportException("unicv.db rusak (ukuran tidak cocok).");
        int binTreeMax = (PAGE - 16) / 20; // 50
        List<UnicvTable> tables = new ArrayList<>();
        int pos = PAGE;
        while (pos < data.length) {
            byte[] page = Arrays.copyOfRange(data, pos, pos + PAGE);
            boolean blank = true;
            for (byte b : page) if (b != 0) { blank = false; break; }
            if (blank) { pos += PAGE; continue; }
            if (!"SCEIFTBL".equals(new String(page, 0, 8, StandardCharsets.US_ASCII)))
                throw new ImportException("unicv.db rusak (tabel tidak valid).");
            UnicvTable t = new UnicvTable();
            t.version = u32le(page, 8);
            t.numSectors = u32le(page, 20);
            if (u32le(page, 12) != PAGE || u32le(page, 16) != binTreeMax || u32le(page, 24) != SECTOR
                    || (t.version != 1 && t.version != 2))
                throw new ImportException("Format unicv.db tidak didukung importer ini.");
            t.dbseed = t.version == 2 ? Arrays.copyOfRange(page, 52, 72) : null;
            t.icvSalt = (pos + PAGE - PAGE) / PAGE; // halaman tempat data sesudah header ini mulai
            pos += PAGE;
            int remaining = t.numSectors;
            while (remaining > 0) {
                int thisPage = Math.min(remaining, binTreeMax);
                byte[] sigPage = Arrays.copyOfRange(data, pos, pos + PAGE);
                if (u32le(sigPage, 4) != 20 || u32le(sigPage, 8) != thisPage)
                    throw new ImportException("unicv.db rusak (tabel tanda tangan tidak valid).");
                for (int i = 0; i < thisPage; i++)
                    t.signatures.add(Arrays.copyOfRange(sigPage, 16 + i * 20, 16 + (i + 1) * 20));
                pos += PAGE;
                remaining -= thisPage;
            }
            tables.add(t);
        }
        return tables;
    }

    // ------------------------------------------------------------------ SELF

    private static byte[] decryptSelf(byte[] data, byte[] klicensee) throws Exception {
        if (data.length < 32 || data[0] != 'S' || data[1] != 'C' || data[2] != 'E' || data[3] != 0)
            throw new ImportException("Bukan file SELF.");
        // _SCE_HDR = <IIBBHIQQ: magic,version,platform,keyrev,scetype,metaoff,hdrlen,elfsize
        int version = u32le(data, 4), keyRev = data[9] & 0xFF, sceType = u16le(data, 10);
        long metadataOffset = u32le(data, 12) & 0xFFFFFFFFL;
        long headerLength = u64le(data, 16);
        long elfSize = u64le(data, 24);
        if (version != 3 || sceType != 1)
            throw new ImportException("Format SELF tidak didukung (version " + version + ").");
        long appinfoOff = u64le(data, 32 + 24);
        long elfOff = u64le(data, 32 + 32);
        long phdrOff = u64le(data, 32 + 40);
        long seginfoOff = u64le(data, 32 + 56);
        long ctrlOff = u64le(data, 32 + 72);
        long ctrlLen = u64le(data, 32 + 80);
        int selfType = u32le(data, (int) appinfoOff + 12);
        long sysVer = u64le(data, (int) appinfoOff + 16);

        byte[] expectedDigest = null;
        long off = ctrlOff, end = ctrlOff + ctrlLen;
        while (off < end) {
            int ctype = u32le(data, (int) off), csize = u32le(data, (int) off + 4);
            long more = u64le(data, (int) off + 8);
            if (ctype == 4 && csize >= 16 + 52) // DIGEST_SHA256 (keys.py ControlType)
                expectedDigest = Arrays.copyOfRange(data, (int) off + 16 + 20, (int) off + 16 + 52);
            if (more == 0 || csize == 0) break;
            off += csize;
        }

        byte[] elfHdr = Arrays.copyOfRange(data, (int) elfOff, (int) elfOff + 52);
        if (elfHdr[0] != 0x7F || elfHdr[1] != 'E' || elfHdr[2] != 'L' || elfHdr[3] != 'F')
            throw new ImportException("Header ELF di dalam SELF rusak.");
        long ePhoff = u32le(elfHdr, 28) & 0xFFFFFFFFL;
        int ePhentsize = u16le(elfHdr, 42), ePhnum = u16le(elfHdr, 44);
        if (ePhentsize != 32) throw new ImportException("Ukuran program header ELF tidak terduga.");

        // Seginfo per program header.
        long[][] segInfos = new long[ePhnum][];
        boolean anyEncrypted = false;
        for (int i = 0; i < ePhnum; i++) {
            int o = (int) seginfoOff + i * 32;
            segInfos[i] = new long[] {u64le(data, o), u64le(data, o + 8),
                    u32le(data, o + 16) & 0xFFFFFFFFL, u32le(data, o + 24) & 0xFFFFFFFFL};
            if (segInfos[i][3] == 1) anyEncrypted = true; // plaintext == NO
        }

        // Metadata: kunci per segmen.
        List<Object[]> segs = new ArrayList<>(); // {idx, compressed, key, iv}
        if (anyEncrypted) {
            byte[] body = Arrays.copyOfRange(data, (int) metadataOffset + 48, (int) headerLength);
            VitaKeys.Entry meta = VitaKeys.selfKey(0, selfType, sysVer, keyRev);
            if (meta == null) throw new ImportException("Kunci metadata SELF tidak ditemukan.");
            byte[] infoCt = Arrays.copyOf(body, 64);
            if (selfType == 8) { // APP / NPDRM
                if (klicensee == null || klicensee.length != 16)
                    throw new ImportException("SELF NPDRM butuh work.bin yang cocok.");
                int npdrmRev = keyRev < 2 ? 0 : 1;
                VitaKeys.Entry npdrm = VitaKeys.selfKey(1, 8, sysVer, npdrmRev);
                if (npdrm == null) throw new ImportException("Kunci NPDRM tidak ditemukan.");
                Cipher c1 = Cipher.getInstance("AES/CBC/NoPadding");
                c1.init(Cipher.DECRYPT_MODE, new SecretKeySpec(npdrm.key, "AES"), new IvParameterSpec(npdrm.iv));
                byte[] titleKey = c1.doFinal(klicensee);
                Cipher c2 = Cipher.getInstance("AES/CBC/NoPadding");
                c2.init(Cipher.DECRYPT_MODE, new SecretKeySpec(titleKey, "AES"), new IvParameterSpec(npdrm.iv));
                infoCt = c2.doFinal(infoCt);
            }
            Cipher cm = Cipher.getInstance("AES/CBC/NoPadding");
            cm.init(Cipher.DECRYPT_MODE, new SecretKeySpec(meta.key, "AES"), new IvParameterSpec(meta.iv));
            byte[] infoPt = cm.doFinal(infoCt);
            byte[] segKey = Arrays.copyOfRange(infoPt, 0, 16);
            byte[] segIv = Arrays.copyOfRange(infoPt, 32, 48);
            for (int i = 16; i < 32; i++)
                if (infoPt[i] != 0) throw new ImportException("work.bin/kunci SELF salah (padding metadata).");
            for (int i = 48; i < 64; i++)
                if (infoPt[i] != 0) throw new ImportException("work.bin/kunci SELF salah (padding metadata).");
            Cipher cr = Cipher.getInstance("AES/CBC/NoPadding");
            cr.init(Cipher.DECRYPT_MODE, new SecretKeySpec(segKey, "AES"), new IvParameterSpec(segIv));
            byte[] rest = cr.doFinal(body, 64, body.length - 64);
            int sectionCount = u32le(rest, 12), keyCount = u32le(rest, 16);
            int secStart = 32, vaultStart = secStart + sectionCount * 48;
            for (int i = 0; i < sectionCount; i++) {
                int o = secStart + i * 48;
                int segIdx = u32le(rest, o + 20);
                int encryption = u32le(rest, o + 32);
                int keyIdx = u32le(rest, o + 36), ivIdx = u32le(rest, o + 40);
                int compression = u32le(rest, o + 44);
                if (encryption == 3) { // AES128CTR (keys.py EncryptionType)
                    segs.add(new Object[] {segIdx, compression == 2,
                            Arrays.copyOfRange(rest, vaultStart + keyIdx * 16, vaultStart + keyIdx * 16 + 16),
                            Arrays.copyOfRange(rest, vaultStart + ivIdx * 16, vaultStart + ivIdx * 16 + 16)});
                }
            }
            if (!segs.isEmpty() && segs.size() != ePhnum)
                throw new ImportException("Metadata SELF tidak konsisten dengan program header.");
        }

        byte[] out = new byte[(int) elfSize];
        System.arraycopy(elfHdr, 0, out, 0, 52);
        System.arraycopy(data, (int) phdrOff, out, (int) ePhoff, ePhnum * 32);
        for (int i = 0; i < ePhnum; i++) {
            int idx = segs.isEmpty() ? i : (Integer) segs.get(i)[0];
            int po = (int) phdrOff + idx * 32;
            long pOffset = u32le(data, po + 4) & 0xFFFFFFFFL;
            long pFilesz = u32le(data, po + 16) & 0xFFFFFFFFL;
            if (pFilesz == 0) continue;
            long sOff = segInfos[idx][0], sSize = segInfos[idx][1];
            boolean sCompressed = segInfos[idx][2] == 2;
            boolean sPlaintext = segInfos[idx][3] != 1;
            byte[] raw = Arrays.copyOfRange(data, (int) sOff, (int) (sOff + sSize));
            if (!sPlaintext) {
                Object[] seg = segs.get(i);
                raw = aes("CTR", (byte[]) seg[2], (byte[]) seg[3]).doFinal(raw);
            }
            if (sCompressed) {
                try (InflaterInputStream in = new InflaterInputStream(new java.io.ByteArrayInputStream(raw))) {
                    raw = readStreamFully(in);
                }
            }
            if (raw.length != pFilesz)
                throw new ImportException("Segmen SELF " + idx + " ukurannya tidak cocok setelah dekripsi.");
            System.arraycopy(raw, 0, out, (int) pOffset, raw.length);
        }
        if (expectedDigest != null) {
            byte[] got = MessageDigest.getInstance("SHA-256").digest(out);
            if (!MessageDigest.isEqual(got, expectedDigest))
                throw new ImportException("ELF hasil dekripsi tidak cocok dengan digest SELF (work.bin salah?).");
        }
        return out;
    }

    // ------------------------------------------------------------------ impor

    /**
     * Dekripsi PKG + work.bin menjadi pohon app0 di outDir (harus belum ada
     * atau kosong; pemanggil mengelola rename atomik dan pembersihan gagal).
     */
    static Result importPkg(Source pkgSource, byte[] workBin, File outDir, Progress progress) throws Exception {
        return importPkg(pkgSource, workBin, outDir, progress, Kind.BASE);
    }

    static Result importPkg(Source pkgSource, byte[] workBin, File outDir, Progress progress, Kind kind) throws Exception {
        Rif rif = parseRif(workBin);
        Pkg pkg = openPkg(pkgSource);
        if (!EXPECT_TITLE_ID.equals(pkg.titleId))
            throw new ImportException("PKG ini untuk " + pkg.titleId + ", APK ini khusus " + EXPECT_TITLE_ID + ".");
        if (kind == Kind.BASE) {
            if ("gp".equals(pkg.category))
                throw new ImportException("PKG ini patch/update, bukan game dasar v" + EXPECT_VERSION
                        + ". Pasang lewat SYSTEM > Import update / DLC.");
            if ("ac".equals(pkg.category))
                throw new ImportException("PKG ini DLC, bukan game dasar. Pasang lewat SYSTEM > Import update / DLC.");
            if (!EXPECT_VERSION.equals(pkg.version))
                throw new ImportException("Versi PKG " + pkg.version + " tidak cocok; APK ini khusus v" + EXPECT_VERSION + ".");
        } else if (kind == Kind.UPDATE) {
            if (!"gp".equals(pkg.category))
                throw new ImportException("PKG ini bukan patch/update (kategori " + pkg.category + ").");
        } else {
            if (!"ac".equals(pkg.category))
                throw new ImportException("PKG ini bukan DLC (kategori " + pkg.category + ").");
        }
        if (!pkg.contentId.equals(rif.contentId))
            throw new ImportException("work.bin untuk " + rif.contentId + ", bukan untuk PKG ini (" + pkg.contentId + ").");

        PkgEntry filesDbEntry = pkg.entries.get("sce_pfs/files.db");
        PkgEntry unicvEntry = pkg.entries.get("sce_pfs/unicv.db");
        if (filesDbEntry == null || unicvEntry == null)
            throw new ImportException("PKG tidak berisi sce_pfs/files.db + unicv.db; bukan PKG game yang utuh.");
        byte[] filesDbBytes = pkg.ctrRead(filesDbEntry, 0, (int) filesDbEntry.dataSize);
        byte[] unicvBytes = pkg.ctrRead(unicvEntry, 0, (int) unicvEntry.dataSize);
        FilesDb db = parseFilesDb(filesDbBytes, rif.klicensee);
        List<UnicvTable> tables = parseUnicvDb(unicvBytes);

        long totalPlain = 0;
        for (PfsFile f : db.files) totalPlain += f.size;
        if (progress != null) progress.onProgress(0, totalPlain, "Memverifikasi PKG dan work.bin");

        // Cocokkan tabel unicv ke file lewat HMAC sektor pertama (unicv.db tanpa nama file).
        Map<String, byte[]> firstSectors = new HashMap<>();
        for (PfsFile f : db.files) {
            if (f.size == 0) continue;
            PkgEntry e = pkg.entries.get(f.path);
            if (e == null) throw new ImportException("File " + f.path + " ada di files.db tapi hilang dari PKG.");
            if (e.dataSize != f.size)
                throw new ImportException("Ukuran " + f.path + " di PKG tidak cocok dengan files.db.");
            firstSectors.put(f.path, pkg.ctrRead(e, 0, (int) Math.min(SECTOR, f.size)));
        }
        Map<String, UnicvTable> tableByPath = new HashMap<>();
        Set<String> remaining = new HashSet<>(firstSectors.keySet());
        for (UnicvTable t : tables) {
            if (t.numSectors == 0) continue;
            byte[] secret = deriveSecret(rif.klicensee, db.filesSalt, t.icvSalt);
            byte[] sigKey = hmacSha1(secret, le32(0));
            String found = null;
            for (String path : remaining) {
                if (MessageDigest.isEqual(hmacSha1(sigKey, firstSectors.get(path)), t.signatures.get(0))) {
                    found = path;
                    break;
                }
            }
            if (found == null)
                throw new ImportException("Ada file game yang tidak cocok dengan unicv.db (work.bin salah atau PKG rusak).");
            tableByPath.put(found, t);
            remaining.remove(found);
        }

        if (!outDir.mkdirs() && !outDir.isDirectory())
            throw new IOException("Tidak bisa membuat folder tujuan " + outDir);
        Result result = new Result();
        result.titleId = pkg.titleId;
        result.title = pkg.title;
        result.version = pkg.version;
        result.contentId = pkg.contentId;
        result.category = pkg.category;
        if (kind == Kind.DLC) {
            int at = pkg.contentId.indexOf("_00-");
            String addon = at >= 0 ? pkg.contentId.substring(at + 4) : "";
            if (!addon.matches("[A-Za-z0-9_]{1,16}"))
                throw new ImportException("Nama DLC dari content ID tidak valid: " + pkg.contentId);
            result.addon = addon;
        }
        result.plainBytes = totalPlain;
        for (String dir : db.dirs) {
            new File(outDir, dir).mkdirs();
            result.dirsCreated++;
        }

        long done = 0;
        for (PfsFile f : db.files) {
            if (kind == Kind.UPDATE && updateCodePath(f.path)) {
                result.filesSkipped++;
                done += f.size;
                continue;
            }
            File dest = new File(outDir, f.path);
            File parent = dest.getParentFile();
            if (parent != null) parent.mkdirs();
            if (f.size == 0) {
                try (OutputStream out = new FileOutputStream(dest)) { /* kosong */ }
                result.filesWritten++;
                continue;
            }
            boolean encrypted;
            if (f.type == 0x4006 || f.type == 0x4007) encrypted = false;
            else if (f.type == 0x0001 || f.type == 0x0006 || f.type == 0x0007) encrypted = true;
            else throw new ImportException("Tipe file PFS tidak dikenal untuk " + f.path + ".");
            UnicvTable table = tableByPath.get(f.path);
            if (table == null)
                throw new ImportException("Tidak ada tabel unicv untuk " + f.path + ".");
            long sectors = (f.size + SECTOR - 1) / SECTOR;
            if (sectors != table.numSectors)
                throw new ImportException("Jumlah sektor " + f.path + " tidak cocok dengan unicv.db.");

            byte[] tweakKey;
            if (table.dbseed != null) {
                tweakKey = Arrays.copyOf(hmacSha1(HMAC_KEY0, table.dbseed), 16);
            } else {
                byte[] msg = db.filesSalt == 0 ? le32(table.icvSalt)
                        : new byte[] {(byte) db.filesSalt, (byte) (db.filesSalt >> 8),
                                (byte) (db.filesSalt >> 16), (byte) (db.filesSalt >> 24),
                                (byte) table.icvSalt, (byte) (table.icvSalt >> 8),
                                (byte) (table.icvSalt >> 16), (byte) (table.icvSalt >> 24)};
                tweakKey = Arrays.copyOf(hmacSha1(HMAC_KEY0, msg), 16);
            }
            byte[] drvKey = encrypted ? f00dUnwrap(rif.klicensee) : null;
            byte[] secret = deriveSecret(rif.klicensee, db.filesSalt, table.icvSalt);
            PkgEntry entry = pkg.entries.get(f.path);

            try (OutputStream out = new FileOutputStream(dest)) {
                for (int s = 0; s < sectors; s++) {
                    long pos = (long) s * SECTOR;
                    int len = (int) Math.min(SECTOR, f.size - pos);
                    byte[] chunk = pkg.ctrRead(entry, pos, len);
                    byte[] sigKey = hmacSha1(secret, le32(s));
                    if (!MessageDigest.isEqual(hmacSha1(sigKey, chunk), table.signatures.get(s)))
                        throw new ImportException("Verifikasi sektor gagal di " + f.path
                                + " (work.bin salah atau PKG rusak).");
                    if (encrypted) {
                        byte[] tweak = new byte[16];
                        long v = (long) SECTOR * s;
                        for (int i = 0; i < 8; i++) tweak[i] = (byte) (v >> (8 * i));
                        for (int i = 0; i < 16; i++) tweak[i] ^= tweakKey[i];
                        chunk = cbcCts(drvKey, tweak, chunk, false);
                    }
                    out.write(chunk);
                    done += len;
                    if (progress != null) progress.onProgress(done, totalPlain, "Mendekripsi file game");
                }
            }
            result.filesWritten++;
        }

        // SELF -> .elf di sebelahnya (eboot.bin, sce_module/*.suprx, ...).
        // Update/DLC: kode tidak didekripsi/dijalankan (lihat Kind).
        if (kind != Kind.BASE) {
            String meta = "{\"kind\":\"" + kind.name().toLowerCase(java.util.Locale.ROOT)
                    + "\",\"version\":\"" + pkg.version + "\",\"content_id\":\"" + pkg.contentId
                    + "\",\"files\":" + result.filesWritten + ",\"skipped_code\":" + result.filesSkipped + "}";
            try (OutputStream out = new FileOutputStream(new File(outDir, ".import.json"))) {
                out.write(meta.getBytes(StandardCharsets.UTF_8));
            }
            if (progress != null) progress.onProgress(totalPlain, totalPlain, "Selesai");
            return result;
        }
        if (progress != null) progress.onProgress(totalPlain, totalPlain, "Mendekripsi executable");
        List<File> selfs = new ArrayList<>();
        collectSelfs(outDir, selfs);
        for (File self : selfs) {
            byte[] data;
            try (InputStream in = new FileInputStream(self)) { data = readStreamFully(in); }
            byte[] elf;
            try {
                elf = decryptSelf(data, rif.klicensee);
            } catch (ImportException e) {
                String rel = outDir.toPath().relativize(self.toPath()).toString().replace(File.separatorChar, '/');
                if (rel.startsWith("sce_sys/")) continue; // right.suprx dsb: bukan kode game
                throw e;
            }
            try (OutputStream out = new FileOutputStream(new File(self.getPath() + ".elf"))) {
                out.write(elf);
            }
            result.selfsDecrypted++;
        }

        // Bukti build yang sama dengan libmain hasil recompile.
        File ebootElf = new File(outDir, "eboot.bin.elf");
        if (!ebootElf.isFile())
            throw new ImportException("eboot.bin.elf tidak dihasilkan; PKG tidak lengkap.");
        String hash = sha256Hex(ebootElf);
        if (!EXPECT_EBOOT_ELF_SHA256.equals(hash))
            throw new ImportException("Executable hasil dekripsi tidak cocok dengan build APK ini (SHA-256 berbeda).");

        String gameJson = "{\n"
                + "  \"title_id\": \"" + pkg.titleId + "\",\n"
                + "  \"title\": \"" + pkg.title + "\",\n"
                + "  \"version\": \"" + pkg.version + "\",\n"
                + "  \"content_id\": \"" + pkg.contentId + "\",\n"
                + "  \"category\": \"" + pkg.category + "\",\n"
                + "  \"source\": \"pkg\",\n"
                + "  \"klicensee_source\": \"license\",\n"
                + "  \"selfs_decrypted\": " + result.selfsDecrypted + ",\n"
                + "  \"selfs_failed\": 0\n"
                + "}";
        try (OutputStream out = new FileOutputStream(new File(outDir, "game.json"))) {
            out.write(gameJson.getBytes(StandardCharsets.UTF_8));
        }
        if (progress != null) progress.onProgress(totalPlain, totalPlain, "Selesai");
        return result;
    }

    /**
     * v164: dekripsi pohon PFS yang sudah terekstrak di disk (zip
     * patch/DLC gaya NoNpDrm: sce_pfs/files.db + unicv.db + file
     * terenkripsi di sebelahnya), bukan dari PKG. Log HP 2026-12-20
     * 06:56 (importer163): zip patch v1.21 lengkap Nelliel terpasang
     * MENTAH sebagai 00-update (70 file, 2,055 GB) karena AddonZipStore
     * mengira zip selalu sudah terdekripsi; game membaca filename.bin
     * terenkripsi (count 4247219426), per-entry overlay mati, open
     * (null) berulang, layar hitam scene0/draw0. Patch satu title
     * memakai klicensee yang sama dengan game dasar (terbukti lokal:
     * files.db patch v1.21 terbuka dengan work.bin dasar), jadi
     * work.bin dasar cukup untuk patch; DLC memakai work.bin-nya.
     *
     * Sama ketatnya dengan jalur PKG: files.db hash-tree, tiap file
     * ada + ukurannya cocok, tabel unicv cocok lewat HMAC sektor
     * pertama, ICV tiap sektor diverifikasi sebelum dekripsi.
     * Gagal di mana pun = ImportException dan pemanggil membuang
     * staging-nya (lapisan lama utuh). File kode dilewati seperti
     * import PKG update/DLC (kind UPDATE juga melewati sce_sys/);
     * sce_pfs/ sendiri tidak pernah ditulis ke hasil.
     */
    static Result decryptPfsTree(File srcRoot, byte[] workBin, File outDir,
                                 Kind kind, Progress progress) throws Exception {
        Rif rif = parseRif(workBin);
        if (!rif.contentId.contains(EXPECT_TITLE_ID))
            throw new ImportException("work.bin untuk " + rif.contentId + ", bukan untuk "
                    + EXPECT_TITLE_ID + ".");
        File filesDbFile = new File(srcRoot, "sce_pfs/files.db");
        File unicvFile = new File(srcRoot, "sce_pfs/unicv.db");
        if (!filesDbFile.isFile() || !unicvFile.isFile())
            throw new ImportException("Zip terenkripsi PFS tapi sce_pfs/files.db + unicv.db "
                    + "tidak lengkap; tidak bisa didekripsi.");
        FilesDb db = parseFilesDb(readStreamFully(new FileInputStream(filesDbFile)), rif.klicensee);
        List<UnicvTable> tables = parseUnicvDb(readStreamFully(new FileInputStream(unicvFile)));

        long totalPlain = 0;
        for (PfsFile f : db.files) totalPlain += f.size;
        if (progress != null) progress.onProgress(0, totalPlain, "Memverifikasi zip terenkripsi dan work.bin");

        Map<String, byte[]> firstSectors = new HashMap<>();
        for (PfsFile f : db.files) {
            if (f.size == 0) continue;
            File src = new File(srcRoot, f.path);
            if (!src.isFile())
                throw new ImportException("File " + f.path + " ada di files.db tapi hilang dari zip.");
            if (src.length() != f.size)
                throw new ImportException("Ukuran " + f.path + " di zip tidak cocok dengan files.db.");
            try (InputStream in = new FileInputStream(src)) {
                firstSectors.put(f.path, readUpTo(in, (int) Math.min(SECTOR, f.size)));
            }
        }
        Map<String, UnicvTable> tableByPath = new HashMap<>();
        Set<String> remaining = new HashSet<>(firstSectors.keySet());
        for (UnicvTable t : tables) {
            if (t.numSectors == 0) continue;
            byte[] secret = deriveSecret(rif.klicensee, db.filesSalt, t.icvSalt);
            byte[] sigKey = hmacSha1(secret, le32(0));
            String found = null;
            for (String path : remaining) {
                if (MessageDigest.isEqual(hmacSha1(sigKey, firstSectors.get(path)), t.signatures.get(0))) {
                    found = path;
                    break;
                }
            }
            if (found == null)
                throw new ImportException("Ada file yang tidak cocok dengan unicv.db "
                        + "(work.bin salah atau zip rusak).");
            tableByPath.put(found, t);
            remaining.remove(found);
        }

        if (!outDir.mkdirs() && !outDir.isDirectory())
            throw new IOException("Tidak bisa membuat folder tujuan " + outDir);
        Result result = new Result();
        result.titleId = EXPECT_TITLE_ID;
        result.contentId = rif.contentId;
        result.plainBytes = totalPlain;
        for (String dir : db.dirs) {
            String low = dir.toLowerCase(java.util.Locale.ROOT);
            if (low.equals("sce_pfs") || low.startsWith("sce_pfs/")
                    || (kind == Kind.UPDATE && updateCodePath(dir + "/x")))
                continue;   /* folder kode/sce_pfs tidak dibuat sama sekali */
            new File(outDir, dir).mkdirs();
            result.dirsCreated++;
        }

        long done = 0;
        for (PfsFile f : db.files) {
            boolean code = kind == Kind.UPDATE ? updateCodePath(f.path)
                    : ModStore.isCodeFile(f.path);
            if (code || f.path.toLowerCase(java.util.Locale.ROOT).startsWith("sce_pfs/")) {
                result.filesSkipped++;
                done += f.size;
                continue;
            }
            File dest = new File(outDir, f.path);
            File parent = dest.getParentFile();
            if (parent != null) parent.mkdirs();
            if (f.size == 0) {
                try (OutputStream out = new FileOutputStream(dest)) { /* kosong */ }
                result.filesWritten++;
                continue;
            }
            boolean encrypted;
            if (f.type == 0x4006 || f.type == 0x4007) encrypted = false;
            else if (f.type == 0x0001 || f.type == 0x0006 || f.type == 0x0007) encrypted = true;
            else throw new ImportException("Tipe file PFS tidak dikenal untuk " + f.path + ".");
            UnicvTable table = tableByPath.get(f.path);
            if (table == null)
                throw new ImportException("Tidak ada tabel unicv untuk " + f.path + ".");
            long sectors = (f.size + SECTOR - 1) / SECTOR;
            if (sectors != table.numSectors)
                throw new ImportException("Jumlah sektor " + f.path + " tidak cocok dengan unicv.db.");

            byte[] tweakKey;
            if (table.dbseed != null) {
                tweakKey = Arrays.copyOf(hmacSha1(HMAC_KEY0, table.dbseed), 16);
            } else {
                byte[] msg = db.filesSalt == 0 ? le32(table.icvSalt)
                        : new byte[] {(byte) db.filesSalt, (byte) (db.filesSalt >> 8),
                                (byte) (db.filesSalt >> 16), (byte) (db.filesSalt >> 24),
                                (byte) table.icvSalt, (byte) (table.icvSalt >> 8),
                                (byte) (table.icvSalt >> 16), (byte) (table.icvSalt >> 24)};
                tweakKey = Arrays.copyOf(hmacSha1(HMAC_KEY0, msg), 16);
            }
            byte[] drvKey = encrypted ? f00dUnwrap(rif.klicensee) : null;
            byte[] secret = deriveSecret(rif.klicensee, db.filesSalt, table.icvSalt);

            try (InputStream in = new FileInputStream(new File(srcRoot, f.path));
                 OutputStream out = new FileOutputStream(dest)) {
                for (int s = 0; s < sectors; s++) {
                    long pos = (long) s * SECTOR;
                    int len = (int) Math.min(SECTOR, f.size - pos);
                    byte[] chunk = readUpTo(in, len);
                    if (chunk.length != len)
                        throw new ImportException("File " + f.path + " terpotong di zip.");
                    byte[] sigKey = hmacSha1(secret, le32(s));
                    if (!MessageDigest.isEqual(hmacSha1(sigKey, chunk), table.signatures.get(s)))
                        throw new ImportException("Verifikasi sektor gagal di " + f.path
                                + " (work.bin salah atau zip rusak).");
                    if (encrypted) {
                        byte[] tweak = new byte[16];
                        long v = (long) SECTOR * s;
                        for (int i = 0; i < 8; i++) tweak[i] = (byte) (v >> (8 * i));
                        for (int i = 0; i < 16; i++) tweak[i] ^= tweakKey[i];
                        chunk = cbcCts(drvKey, tweak, chunk, false);
                    }
                    out.write(chunk);
                    done += len;
                    if (progress != null) progress.onProgress(done, totalPlain, "Mendekripsi file update/DLC");
                }
            }
            result.filesWritten++;
        }
        if (progress != null) progress.onProgress(totalPlain, totalPlain, "Selesai");
        return result;
    }

    private static byte[] readUpTo(InputStream in, int len) throws IOException {
        byte[] buf = new byte[len];
        int got = 0;
        while (got < len) {
            int k = in.read(buf, got, len - got);
            if (k < 0) break;
            got += k;
        }
        return got == len ? buf : Arrays.copyOf(buf, got);
    }

    private static void collectSelfs(File dir, List<File> out) throws IOException {
        File[] children = dir.listFiles();
        if (children == null) return;
        Arrays.sort(children);
        for (File child : children) {
            if (child.isDirectory()) {
                collectSelfs(child, out);
            } else if (!child.getName().endsWith(".elf")) {
                try (InputStream in = new FileInputStream(child)) {
                    byte[] magic = new byte[4];
                    int got = 0;
                    while (got < 4) { int k = in.read(magic, got, 4 - got); if (k < 0) break; got += k; }
                    if (got < 4) magic = Arrays.copyOf(magic, got);
                    if (magic.length == 4 && magic[0] == 'S' && magic[1] == 'C' && magic[2] == 'E' && magic[3] == 0)
                        out.add(child);
                }
            }
        }
    }

    private static byte[] readStreamFully(InputStream in) throws IOException {
        java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
        byte[] buf = new byte[1 << 16];
        for (int k; (k = in.read(buf)) > 0; ) out.write(buf, 0, k);
        return out.toByteArray();
    }

    private static String sha256Hex(File f) throws Exception {
        MessageDigest md = MessageDigest.getInstance("SHA-256");
        try (InputStream in = new FileInputStream(f)) {
            byte[] buf = new byte[1 << 20];
            for (int k; (k = in.read(buf)) > 0; ) md.update(buf, 0, k);
        }
        StringBuilder sb = new StringBuilder();
        for (byte b : md.digest()) sb.append(String.format("%02x", b));
        return sb.toString();
    }
}
