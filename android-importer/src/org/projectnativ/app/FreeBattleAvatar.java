/* Senran v181: avatar panel Free Battle launcher, port Java dari
 * nativ-SP/runtime/ui/fb_avatar.h (panel native). Ikon wajah chibi
 * yang sama dengan daftar Karakter Ruang Ganti, dibaca SAAT RUNTIME
 * dari data impor pengguna sendiri -- tidak ada aset game yang
 * dibundel ke APK. Sumber Ui/chr_icon.cat: CAT leaf nama
 * dui_tex_mini_plNN + leaf GXT tekstur BC1/BC3 Morton-swizzled;
 * indeks GXT bukan id karakter, pemetaan wajib lewat nama.
 * Prioritas sama dengan yang diserve game: mod pengguna ON urutan
 * nama (folder pertama menang, .off dilewati, 00-update dilewati
 * base-coherent v169), lalu entri base Chunk. Semua gagal = array
 * null, panel menggambar inisial (tidak crash). */
package org.projectnativ.app;

import android.graphics.Bitmap;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

final class FreeBattleAvatar {
    private static final int CELL = 128;

    private FreeBattleAvatar() {}

    /* Bitmap[28] per id karakter (null = inisial), atau null total. */
    static Bitmap[] load(File fs, FreeBattleStore store) {
        try {
            List<String> mods = modCandidates(fs);
            for (String name : mods) {
                File f = new File(fs, "repatch/" + name + "/Ui/chr_icon.cat");
                try {
                    Bitmap[] out = parse(Files.readAllBytes(f.toPath()));
                    if (out != null) return out;
                } catch (Exception ignored) { /* sumber berikutnya */ }
            }
            try {
                Bitmap[] out = parse(store.extractInternal("Ui/chr_icon.cat"));
                if (out != null) return out;
            } catch (Exception ignored) { /* inisial */ }
        } catch (Exception ignored) { /* inisial */ }
        return null;
    }

    private static List<String> modCandidates(File fs) {
        List<String> names = new ArrayList<>();
        File dir = new File(fs, "repatch");
        File[] kids = dir.listFiles();
        if (kids == null) return names;
        for (File k : kids) {
            String nm = k.getName();
            if (!k.isDirectory() || nm.startsWith(".") || nm.endsWith(".off"))
                continue;
            if (nm.equals("00-update")) continue;
            if (!new File(k, "Ui/chr_icon.cat").isFile()) continue;
            if (new File(dir, nm + ".off").isFile()) continue; /* mod OFF */
            names.add(nm);
        }
        Collections.sort(names);
        return names;
    }

    /* ---- CAT: cari leaf nama + leaf GXT (rekursif, batas dicek) ---- */
    private static final class Leaves {
        int namesOff = -1, namesLen, gxtOff = -1, gxtLen;
    }

    private static int rd32(byte[] d, int off) {
        return (d[off] & 0xff) | (d[off + 1] & 0xff) << 8
                | (d[off + 2] & 0xff) << 16 | (d[off + 3] & 0xff) << 24;
    }

    private static boolean catNode(byte[] d, int off, int size,
                                   Leaves out, int depth) {
        if (depth > 8 || size < 28 || off < 0 || off + size > d.length)
            return false;
        int flags = rd32(d, off), count = rd32(d, off + 4);
        int type = rd32(d, off + 8);
        if (flags > 1 || count < 1 || count > 512 || type > 16) return false;
        int table = flags != 0 ? off + 12 : off + 20;
        if (flags == 0 && (rd32(d, off + 12) != 64 || rd32(d, off + 16) != 0))
            return false;
        if (table + count * 8 > off + size) return false;
        for (int i = 0; i < count; i++) {
            int o = rd32(d, table + 4 * i);
            int s = rd32(d, table + 4 * count + 4 * i);
            if (o <= 0 || o % 64 != 0 || s <= 0 || o >= size || s > size - o)
                return false;
            int child = off + o;
            if (s >= 4 && d[child] == 'G' && d[child + 1] == 'X'
                    && d[child + 2] == 'T' && d[child + 3] == 0) {
                out.gxtOff = child; out.gxtLen = s;
            } else if (s > 16 && s < 65536
                    && new String(d, child, 13, StandardCharsets.US_ASCII)
                            .equals("dui_tex_mini_")) {
                out.namesOff = child; out.namesLen = s;
            } else {
                catNode(d, child, s, out, depth + 1); /* leaf lain diabaikan */
            }
        }
        return true;
    }

    private static Bitmap[] parse(byte[] d) {
        if (d == null || d.length < 128) return null;
        Leaves lv = new Leaves();
        if (!catNode(d, 0, d.length, lv, 0)) return null;
        if (lv.namesOff < 0 || lv.gxtOff < 0 || lv.gxtLen < 32) return null;
        int texCount = rd32(d, lv.gxtOff + 8);
        int dataOff = rd32(d, lv.gxtOff + 12);
        if (texCount < 1 || texCount > 256
                || 32L + texCount * 32L > lv.gxtLen || dataOff >= lv.gxtLen)
            return null;
        Bitmap[] out = new Bitmap[28];
        int filled = 0;
        int pos = lv.namesOff, namesEnd = lv.namesOff + lv.namesLen;
        for (int i = 0; i < texCount && pos < namesEnd; i++) {
            int end = pos;
            while (end < namesEnd && d[end] != ',' && d[end] != '\r'
                    && d[end] != '\n') end++;
            int nl = end - pos;
            int id = -1;
            if (nl == 17 && new String(d, pos, 15, StandardCharsets.US_ASCII)
                            .equals("dui_tex_mini_pl")
                    && Character.isDigit((char) d[pos + 15])
                    && Character.isDigit((char) d[pos + 16]))
                id = (d[pos + 15] - '0') * 10 + (d[pos + 16] - '0');
            while (end < namesEnd && (d[end] == ',' || d[end] == '\r'
                    || d[end] == '\n')) end++;
            pos = end;
            if (!FreeBattleStore.charOk(id) || out[id] != null) continue;
            int rec = lv.gxtOff + 32 + i * 32;
            int toff = rd32(d, rec), tsize = rd32(d, rec + 4);
            int fmt = rd32(d, rec + 20);
            int w = (d[rec + 24] & 0xff) | (d[rec + 25] & 0xff) << 8;
            int h = (d[rec + 26] & 0xff) | (d[rec + 27] & 0xff) << 8;
            if (toff < 0 || toff >= lv.gxtLen || tsize < 0
                    || tsize > lv.gxtLen - toff) continue;
            Bitmap bmp = decodeTex(d, lv.gxtOff + toff, tsize, w, h, fmt);
            if (bmp != null) { out[id] = bmp; filled++; }
        }
        return filled > 0 ? out : null;
    }

    /* ---- BC1/BC3 + Morton (port gxt_bc.py lewat fb_avatar.h) ---- */
    private static int bits(int n) {
        int b = 0; while ((1 << b) < n) b++; return b;
    }

    private static int morton(int x, int y, int bw, int bh) {
        int idx = 0;
        int bx = bits(bw), by = bits(bh);
        int common = Math.min(bx, by);
        for (int bit = 0; bit < common; bit++) {
            idx |= ((y >> bit) & 1) << (2 * bit);
            idx |= ((x >> bit) & 1) << (2 * bit + 1);
        }
        if (by > common) idx |= (y >> common) << (2 * common);
        if (bx > common) idx |= (x >> common) << (2 * common);
        return idx;
    }

    private static void rgb565(int c, int[] rgb) {
        int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        rgb[0] = (r << 3) | (r >> 2);
        rgb[1] = (g << 2) | (g >> 4);
        rgb[2] = (b << 3) | (b >> 2);
    }

    /* blok BC1 -> 16 piksel ARGB; bc3 = palet selalu 4 warna */
    private static void bc1Block(byte[] d, int off, boolean bc3, int[] px) {
        int c0 = (d[off] & 0xff) | (d[off + 1] & 0xff) << 8;
        int c1 = (d[off + 2] & 0xff) | (d[off + 3] & 0xff) << 8;
        int[][] pal = new int[4][4];
        int[] rgb = new int[3];
        rgb565(c0, rgb); pal[0] = new int[] {rgb[0], rgb[1], rgb[2], 255};
        rgb565(c1, rgb); pal[1] = new int[] {rgb[0], rgb[1], rgb[2], 255};
        if (c0 > c1 || bc3) {
            for (int ch = 0; ch < 3; ch++) {
                pal[2][ch] = (2 * pal[0][ch] + pal[1][ch] + 1) / 3;
                pal[3][ch] = (pal[0][ch] + 2 * pal[1][ch] + 1) / 3;
            }
            pal[2][3] = pal[3][3] = 255;
        } else {
            for (int ch = 0; ch < 3; ch++)
                pal[2][ch] = (pal[0][ch] + pal[1][ch] + 1) / 2;
            pal[2][3] = 255;
            pal[3] = new int[] {0, 0, 0, 0};
        }
        int bits32 = rd32(d, off + 4);
        for (int i = 0; i < 16; i++) {
            int[] p = pal[(bits32 >> (2 * i)) & 3];
            px[i] = p[3] << 24 | p[0] << 16 | p[1] << 8 | p[2];
        }
    }

    private static void bc3Alpha(byte[] d, int off, int[] px) {
        int a0 = d[off] & 0xff, a1 = d[off + 1] & 0xff;
        int[] pal = new int[8];
        pal[0] = a0; pal[1] = a1;
        if (a0 > a1) {
            for (int i = 1; i < 7; i++)
                pal[1 + i] = ((7 - i) * a0 + i * a1 + 3) / 7;
        } else {
            for (int i = 1; i < 5; i++)
                pal[1 + i] = ((5 - i) * a0 + i * a1 + 2) / 5;
            pal[6] = 0; pal[7] = 255;
        }
        long bits48 = 0;
        for (int i = 0; i < 6; i++)
            bits48 |= (long) (d[off + 2 + i] & 0xff) << (8 * i);
        for (int i = 0; i < 16; i++) {
            int a = pal[(int) ((bits48 >> (3 * i)) & 7)];
            px[i] = a << 24 | (px[i] & 0x00ffffff);
        }
    }

    /* tekstur GXT swizzled -> Bitmap CELL, crop bbox alpha */
    private static Bitmap decodeTex(byte[] d, int off, int size,
                                    int w, int h, int fmt) {
        boolean bc3 = fmt == 0x87000000;
        if (!bc3 && fmt != 0x85000000) return null;
        if (w < 4 || h < 4 || w % 4 != 0 || h % 4 != 0 || w > 1024 || h > 1024)
            return null;
        int bw = w / 4, bh = h / 4, bb = bc3 ? 16 : 8;
        if (size < bw * bh * bb) return null;
        int[] img = new int[w * h];
        int[] px = new int[16];
        for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
            int blk = off + morton(bx, by, bw, bh) * bb;
            if (bc3) { bc1Block(d, blk + 8, true, px); bc3Alpha(d, blk, px); }
            else bc1Block(d, blk, false, px);
            for (int i = 0; i < 16; i++)
                img[(by * 4 + i / 4) * w + bx * 4 + i % 4] = px[i];
        }
        int[] cell = new int[CELL * CELL];
        for (int y = 0; y < CELL; y++) for (int x = 0; x < CELL; x++)
            cell[y * CELL + x] = img[(y * h / CELL) * w + x * w / CELL];
        int x0 = CELL, y0 = CELL, x1 = -1, y1 = -1;
        for (int y = 0; y < CELL; y++) for (int x = 0; x < CELL; x++) {
            if ((cell[y * CELL + x] >>> 24) < 24) continue;
            x0 = Math.min(x0, x); x1 = Math.max(x1, x);
            y0 = Math.min(y0, y); y1 = Math.max(y1, y);
        }
        if (x1 < 0) return Bitmap.createBitmap(cell, CELL, CELL,
                Bitmap.Config.ARGB_8888);
        x0 = Math.max(0, x0 - 2); y0 = Math.max(0, y0 - 2);
        x1 = Math.min(CELL, x1 + 3); y1 = Math.min(CELL, y1 + 3);
        return Bitmap.createBitmap(cell, y0 * CELL + x0, CELL,
                x1 - x0, y1 - y0, Bitmap.Config.ARGB_8888);
    }
}
