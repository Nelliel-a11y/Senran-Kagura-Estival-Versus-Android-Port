# Generate VitaKeys.java from nativ-SP's vitadecrypt key tables (GPL-2.0-or-later).
# Values are written to the Java file only, never printed.
import sys
sys.path.insert(0, 'nativ-SP/decrypt')
from vitadecrypt import keys as K

out = []
out.append('package org.projectnativ.app;')
out.append('')
out.append('/* Fixed Vita key material, generated from nativ-SP decrypt/vitadecrypt/keys.py')
out.append(' * (Project Nativ / nativ-SP, GPL-2.0-or-later; originally Vita3K sce_utils.cpp')
out.append(' * register_keys variant 1 and pkg.h PKG_VITA_KEY constants). Do not edit by hand:')
out.append(' * regenerate with android-importer/gen_keys.py. */')
out.append('final class VitaKeys {')
out.append('    private VitaKeys() {}')
out.append('')
out.append('    static byte[] hex(String s) {')
out.append('        byte[] b = new byte[s.length() / 2];')
out.append('        for (int i = 0; i < b.length; i++)')
out.append('            b[i] = (byte) Integer.parseInt(s.substring(i * 2, i * 2 + 2), 16);')
out.append('        return b;')
out.append('    }')
out.append('')
out.append('    // PKG outer-layer keys by (ext header data_type2 & 7); only revisions 2-4 exist.')
out.append('    static byte[] pkgKey(int rev) {')
out.append('        switch (rev) {')
for rev in sorted(K.PKG_VITA_KEYS):
    out.append(f'            case {rev}: return hex("{K.PKG_VITA_KEYS[rev].hex()}");')
out.append('            default: return null;')
out.append('        }')
out.append('    }')
out.append('')
out.append('    static final class Entry {')
out.append('        final long minVer, maxVer; final int keyRev; final byte[] key, iv;')
out.append('        Entry(long minVer, long maxVer, int keyRev, String key, String iv) {')
out.append('            this.minVer = minVer; this.maxVer = maxVer; this.keyRev = keyRev;')
out.append('            this.key = hex(key); this.iv = hex(iv);')
out.append('        }')
out.append('    }')
out.append('')
# SELF key store: keytype -> selftype -> entries
store = K.KEYS_SELF._store
for kt in (K.KeyType.METADATA, K.KeyType.NPDRM):
    for st, entries in store.get(kt, {}).get(K.SceType.SELF, {}).items():
        name = f'{kt.name}_{st.name}'
        out.append(f'    static final Entry[] {name} = {{')
        for e in entries:
            maxv = -1 if e.maxver >= (1 << 63) else e.maxver
            out.append(f'        new Entry({e.minver}L, {maxv}L, {e.keyrev}, "{e.key.hex()}", "{e.iv.hex()}"),')
        out.append('    };')
        out.append('')
out.append('    /** keyType 0=METADATA 1=NPDRM; selfType as in the SELF app-info. First match wins,')
out.append('     *  mirroring KeyStore.get in keys.py (sysver range + keyrev). */')
out.append('    static Entry selfKey(int keyType, int selfType, long sysVer, int keyRev) {')
out.append('        Entry[] table = null;')
out.append('        if (keyType == 0) {')
# build switch from actual tables
def emit(kt):
    lines = []
    for st in store.get(kt, {}).get(K.SceType.SELF, {}):
        lines.append(f'            if (selfType == {int(st)}) table = {kt.name}_{st.name};')
    return lines
out += emit(K.KeyType.METADATA)
out.append('        } else if (keyType == 1) {')
out += emit(K.KeyType.NPDRM)
out.append('        }')
out.append('        if (table == null) return null;')
out.append('        for (Entry e : table)')
out.append('            if (sysVer >= e.minVer && (e.maxVer == -1 || sysVer <= e.maxVer) && keyRev == e.keyRev) return e;')
out.append('        return null;')
out.append('    }')
out.append('}')
open('android-importer/src/org/projectnativ/app/VitaKeys.java', 'w').write('\n'.join(out) + '\n')
print('written', sum(len(v) for kt in store.values() for v in kt.get(K.SceType.SELF, {}).values()), 'self key entries')
