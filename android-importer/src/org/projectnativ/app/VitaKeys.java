package org.projectnativ.app;

/* Fixed Vita key material, generated from nativ-SP decrypt/vitadecrypt/keys.py
 * (Project Nativ / nativ-SP, GPL-2.0-or-later; originally Vita3K sce_utils.cpp
 * register_keys variant 1 and pkg.h PKG_VITA_KEY constants). Do not edit by hand:
 * regenerate with android-importer/gen_keys.py. */
final class VitaKeys {
    private VitaKeys() {}

    static byte[] hex(String s) {
        byte[] b = new byte[s.length() / 2];
        for (int i = 0; i < b.length; i++)
            b[i] = (byte) Integer.parseInt(s.substring(i * 2, i * 2 + 2), 16);
        return b;
    }

    // PKG outer-layer keys by (ext header data_type2 & 7); only revisions 2-4 exist.
    static byte[] pkgKey(int rev) {
        switch (rev) {
            case 2: return hex("e31a70c9ce1dd72bf3c0622963f2eccb");
            case 3: return hex("423aca3a2bd5649f9686abad6fd8801f");
            case 4: return hex("af07fd59652527baf13389668b17d9ea");
            default: return null;
        }
    }

    static final class Entry {
        final long minVer, maxVer; final int keyRev; final byte[] key, iv;
        Entry(long minVer, long maxVer, int keyRev, String key, String iv) {
            this.minVer = minVer; this.maxVer = maxVer; this.keyRev = keyRev;
            this.key = hex(key); this.iv = hex(iv);
        }
    }

    static final Entry[] METADATA_SECURE = {
        new Entry(1112396529664L, 1551020064768L, 1, "9d4e4ce92ea1c4576eb9601ec43ec03aae8ec324ecf6de01e918e61d2223ee55", "cfea3ccba454d3279ad7cb0510431434"),
        new Entry(1649267441664L, 3715146711040L, 1, "b1b6feb39a8bd7a2ac584d435e150c624f560d3efb03e745c575e0844569e2d0", "89b4e6bab03b03d49bf0fc927fea8659"),
        new Entry(3723736645632L, 17587891077120L, 1, "59ac7f05e115d758201a3f3461bca0d42bd186f00cfc24263973f622ad9ed30c", "a053b00ba4bf880799b4265c6bc064b5"),
    };

    static final Entry[] METADATA_BOOT = {
        new Entry(1112396529664L, 1649267441664L, 1, "7a7fb1560dcd121cea5e11b90124b13282752f2d5b95d75036ab3a29bb3bd2ab", "6c71642a042a041f1ee3094070b009be"),
        new Entry(1649267441664L, 3715146711040L, 1, "b1b936b512f9a16e51b948622b26f15c53680c77ac332ec25846b839520393ec", "90d527baf7296b5b6a576cfa6b54d266"),
        new Entry(3723736645632L, 17587891077120L, 1, "426fd1d33febbfac560b7957b94f445ae5f1ded2aa70f74db944645dc439122f", "995f1364bb9735fa448b18d886150c85"),
    };

    static final Entry[] METADATA_KERNEL = {
        new Entry(1112396529664L, 1551020064768L, 1, "b4aaf62d48fbd898c240308a9773afe57b8a18d783f0b37932bb21b51386a9a0", "8cd162c5c613376f3e4bea0b8fd5a3d0"),
        new Entry(1649267441664L, 3715146711040L, 1, "849af7e8de5b9c28c38ca74963fcf155e0f200fb08185e46cda87790aaa10d72", "88710e219454a3cbf6d382d4bbd22bfc"),
        new Entry(3723736645632L, 17587891077120L, 1, "18e26df712c362769d4f5e70460d28d88b7b991733de692c2b9463b41ff4b925", "5b13077eea801fc77d492050801fa507"),
    };

    static final Entry[] METADATA_USER = {
        new Entry(1112396529664L, 1551020064768L, 0, "4769935c3b1cb248c3a88a406b1535d5dc2c0279d5901de534dc4a11b8f60804", "0ce906f746d40105660456d827cebd25"),
        new Entry(1649267441664L, -1L, 0, "4769935c3b1cb248c3a88a406b1535d5dc2c0279d5901de534dc4a11b8f60804", "0ce906f746d40105660456d827cebd25"),
        new Entry(0L, 17587891077120L, 1, "613ad6eac63d4e14f51a8c6af18c66621968323b6f205b5e515c16d77bb06671", "adbdaa5041b2094cf2b359301de64171"),
        new Entry(0L, 17587891077120L, 2, "0f2041269b26d6b7ef143e35e83e914629a92f50f3a4cee14cdff63aec641117", "07ef64437f0cb6995e6d785e42796c83"),
        new Entry(0L, 17587891077120L, 3, "3afada34660c6515b539ebbbc79c9c0ada4337c32652ca03c6dd21a1d612d8f4", "7f98a137869b91b1eb9604f81fd74c50"),
        new Entry(0L, 17587891077120L, 4, "8ff491b36713e8aa38de30b303689657f07ae70a8a8b1d7867441c52db39c806", "d9cc7e26ce99053e48f9bef1cb93c184"),
        new Entry(0L, 17587891077120L, 5, "4d71b2fb3d4359fb34445305c88a5e82fa12d34a8308f312aa34b58f6112253a", "04a27133ff0205c96b7f45a60d7d417b"),
    };

    static final Entry[] METADATA_APP = {
        new Entry(0L, 1551020064768L, 0, "aaa508fa5e85eaee597ed2b27804d22287cfadf1df32edc7a7c58e8c9aa8bb36", "cd1bd3a59200cc67a3b804808dc2ae73"),
        new Entry(1649267441664L, -1L, 0, "5661e5fb20cfd1d1dff50c1e59a6ea977d0aa5c5770f53b9cdd4e9451fff55cb", "23d02ff79bf430e2d123869bf0cacaa0"),
        new Entry(0L, -1L, 1, "4181b2df5f5d94d3c80b7d86eacf1928533a49ba58ede2b43cdee7e572568bd4", "b1678c0543b6c1997b63a6f4f3c8fd33"),
        new Entry(0L, -1L, 2, "5282582f17f068f89a260aafb71c58928f45a8d08c681376b07ff9eab1114226", "29672df43e426f41af46d42e8437d449"),
        new Entry(0L, -1L, 3, "270cba370061b87077672adb5142d18844aaed352a9ccee63602b0d740594334", "1cf2454fbf47d76221b91afc3b608c28"),
        new Entry(0L, -1L, 4, "a782bc5a9eddfc49a513ff3e592c4677a8c8920f23c9f11f2558fb9d99a43868", "559b5e658559eb65ebf892c274e098a9"),
        new Entry(0L, -1L, 5, "12d64d0172495226010a687de245a73de028b3561e25e69babc325636f3cae0a", "f149eed1757e5a915b24309795bfc380"),
    };

    static final Entry[] NPDRM_APP = {
        new Entry(0L, -1L, 0, "c10368bf3d2943bc6e5bd05e46a9a7b6", "00000000000000000000000000000000"),
        new Entry(0L, -1L, 1, "16419dd3bfbe8bdc596929b72ce237cd", "00000000000000000000000000000000"),
    };

    /** keyType 0=METADATA 1=NPDRM; selfType as in the SELF app-info. First match wins,
     *  mirroring KeyStore.get in keys.py (sysver range + keyrev). */
    static Entry selfKey(int keyType, int selfType, long sysVer, int keyRev) {
        Entry[] table = null;
        if (keyType == 0) {
            if (selfType == 11) table = METADATA_SECURE;
            if (selfType == 9) table = METADATA_BOOT;
            if (selfType == 7) table = METADATA_KERNEL;
            if (selfType == 13) table = METADATA_USER;
            if (selfType == 8) table = METADATA_APP;
        } else if (keyType == 1) {
            if (selfType == 8) table = NPDRM_APP;
        }
        if (table == null) return null;
        for (Entry e : table)
            if (sysVer >= e.minVer && (e.maxVer == -1 || sysVer <= e.maxVer) && keyRev == e.keyRev) return e;
        return null;
    }
}
