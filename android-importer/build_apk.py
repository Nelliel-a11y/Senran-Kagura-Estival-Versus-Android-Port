#!/usr/bin/env python3
"""Rakit APK importer PKG Senran Kagura dari export nativ-SP yang sudah terverifikasi.

Memakai ulang libmain.so/runtime images/icon dari android-export (hasil
recompile yang sama), mengganti SetupActivity dengan versi importer
(src/), dan menandatangani dengan keystore export yang sama supaya bisa
diinstall menimpa APK uji. APK hasil tidak berisi app0/data game.
"""
import json
import os
import shutil
import subprocess
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # senran-kagura-android/
HERE = os.path.dirname(os.path.abspath(__file__))
EXPORT_APK = os.path.join(ROOT, "android-export", "senran-kagura-estival-versus-pcse00787-uji.apk")
OUT_APK = os.path.join(HERE, "senran-kagura-estival-versus-pcse00787-importer196-test.apk")
WORK = os.path.join(HERE, "work", "apk-build")
TOOLCHAIN = os.path.join(ROOT, "toolchain-android")
BUILD_TOOLS = os.path.join(TOOLCHAIN, "sdk", "build-tools", "36.0.0")
ANDROID_JAR = os.path.join(TOOLCHAIN, "sdk", "platforms", "android-36", "android.jar")
SDL_JAR = os.path.join(TOOLCHAIN, "sdl-java", "classes.jar")
JAVA_HOME = os.path.join(TOOLCHAIN, "jdk")
KEYSTORE = os.path.join(ROOT, "library", "android", "export.keystore")
ID_PATCH_PACKAGE = os.path.join(ROOT, "id-patch", "package")
LAUNCHER_BG = os.path.join(HERE, "assets", "launcher", "bg_loop.mp4")
PACKAGE = "local.nativ.pcse00787"
LABEL = "SENRAN KAGURA ESTIVAL VERSUS (TES)"
VERSION_CODE = 245  # TES SEMENTARA importer196-test (bukan v197): basis vc244 + gate daleman Yoruichi saja; hapus sesudah tes/log selesai, fallback vc244/v196
VERSION_NAME = "1.00-importer196-test"

sys.path.insert(0, os.path.join(ROOT, "nativ-SP"))
from pipeline import apk as nativ_apk  # noqa: E402  (manifest_text upstream, GPL-2.0-or-later)


def run(argv):
    env = dict(os.environ, JAVA_HOME=JAVA_HOME,
               PATH=os.path.join(JAVA_HOME, "bin") + os.pathsep + os.environ.get("PATH", ""))
    print("+", " ".join(argv))
    subprocess.run(argv, check=True, env=env)


def check_id_patch_package():
    """v46: paket patch Bahasa Indonesia wajib schema 2 + delta.bin.gz.
    Build berhenti di sini bila paket belum siap, supaya APK v46 tidak
    terkirim tanpa patch (atau dengan manifest schema lama)."""
    manifest_path = os.path.join(ID_PATCH_PACKAGE, "manifest.json")
    delta_path = os.path.join(ID_PATCH_PACKAGE, "delta.bin.gz")
    for path in (manifest_path, delta_path):
        if not os.path.isfile(path) or os.path.getsize(path) == 0:
            raise SystemExit("paket patch Bahasa Indonesia belum siap, tidak ada/kosong: " + path)
    with open(manifest_path, encoding="utf-8") as f:
        manifest = json.load(f)
    if manifest.get("schema") != 2:
        raise SystemExit("manifest patch schema %r, butuh 2: %s"
                         % (manifest.get("schema"), manifest_path))
    files = (manifest.get("target") or {}).get("files") or []
    ops = manifest.get("ops") or []
    if not manifest.get("patch_id") or not manifest.get("patch_version") or not files or not ops:
        raise SystemExit("manifest patch tidak lengkap (patch_id/patch_version/target.files/ops): "
                         + manifest_path)
    print("patch Bahasa Indonesia %s %s: %d file target, %d ops, delta %d byte"
          % (manifest["patch_id"], manifest["patch_version"], len(files), len(ops),
             os.path.getsize(delta_path)))
    return manifest_path, delta_path


def main():
    id_patch_manifest, id_patch_delta = check_id_patch_package()
    if os.path.isdir(WORK):
        shutil.rmtree(WORK)
    os.makedirs(os.path.join(WORK, "res", "mipmap"))
    os.makedirs(os.path.join(WORK, "res", "xml"))
    shutil.copyfile(os.path.join(HERE, "res", "xml", "game_mode_config.xml"),
                    os.path.join(WORK, "res", "xml", "game_mode_config.xml"))
    os.makedirs(os.path.join(WORK, "assets", "nativ"))
    os.makedirs(os.path.join(WORK, "assets", "licenses"))
    os.makedirs(os.path.join(WORK, "assets", "id-patch"))
    # v47: video background launcher (1280x720 24 fps, tanpa audio, loop
    # crossfade; sumber di android-importer/assets/launcher/). aapt2
    # menyimpan .mp4 tanpa kompresi di APK, jadi SetupActivity bisa
    # memutarnya langsung lewat AssetFileDescriptor tanpa ekstrak.
    if not os.path.isfile(LAUNCHER_BG) or os.path.getsize(LAUNCHER_BG) == 0:
        raise SystemExit("video background launcher tidak ada/kosong: " + LAUNCHER_BG)
    os.makedirs(os.path.join(WORK, "assets", "launcher"))
    shutil.copyfile(LAUNCHER_BG,
                    os.path.join(WORK, "assets", "launcher", "bg_loop.mp4"))
    # v120: tekstur plate sakura launcher (crop sheet kiriman Nelliel).
    # v189: logo.png (ekstrak transparan gambar kiriman Nelliel) ikut.
    # SetupActivity punya fallback prosedural bila aset hilang, tapi
    # build berhenti di sini supaya plate tidak diam-diam tidak ikut.
    for plate in ("logo.png", "plate_main.png", "plate_small.png",
                  "plate_chevron.png", "sakura_gold.png", "petals.png",
                  "divider_gold.png", "gold_bar.png"):
        src_plate = os.path.join(HERE, "assets", "launcher", plate)
        if not os.path.isfile(src_plate) or os.path.getsize(src_plate) == 0:
            raise SystemExit("tekstur plate launcher tidak ada/kosong: " + src_plate)
        shutil.copyfile(src_plate,
                        os.path.join(WORK, "assets", "launcher", plate))
    print("video background launcher: %d byte" % os.path.getsize(LAUNCHER_BG))
    shutil.copyfile(id_patch_manifest,
                    os.path.join(WORK, "assets", "id-patch", "manifest.json"))
    shutil.copyfile(id_patch_delta,
                    os.path.join(WORK, "assets", "id-patch", "delta.bin.gz"))

    # Assets + libs + icon dari export terverifikasi; data.txt diganti mode importer.
    libs = []
    with zipfile.ZipFile(EXPORT_APK) as z:
        for name in z.namelist():
            if name.startswith("assets/nativ/") and name != "assets/nativ/data.txt":
                dest = os.path.join(WORK, name)
                os.makedirs(os.path.dirname(dest), exist_ok=True)
                with open(dest, "wb") as f:
                    f.write(z.read(name))
            elif name.startswith("assets/licenses/"):
                dest = os.path.join(WORK, name)
                with open(dest, "wb") as f:
                    f.write(z.read(name))
            elif name == "res/mipmap/icon.png":
                with open(os.path.join(WORK, name), "wb") as f:
                    f.write(z.read(name))
            elif name.startswith("lib/arm64-v8a/") and name.endswith(".so"):
                dest = os.path.join(WORK, os.path.basename(name))
                with open(dest, "wb") as f:
                    f.write(z.read(name))
                libs.append(dest)
        data_txt = z.read("assets/nativ/data.txt").decode()
    # v3: libmain.so hasil rebuild runtime (window.c v2 + kernel.c fiber-log gate +
    # pack frame_dt IHOOKS untuk opsi 60 fps eksperimental);
    # lib lain tetap dari export terverifikasi.
    # v52 bisect regresi force-close Pantai Tropis (v50/v51 assert Waiter.h:51,
    # v48 aman): LIBMAIN_OVERRIDE menunjuk libmain.so persis v48 sementara
    # shell/launcher/patch tetap v51 -- Nelliel: v52 AMAN, regresi di libmain.
    # v53 bisect: UI + state cache v49 di atas kernel v48 -- bisa masuk tapi
    # FPS combat separuh v52; v54 diet overlay tidak menolong (lebih parah).
    # v55: state cache dicabut, masih drop (20,9 vs 29,1 v52).
    # v56 bisect UI: HUD panel v48 tanpa shadow; opacity/camera/menu_lang tetap.
    # v57: v56 tetap lag (21,3 vs 29,1 v52); opacity/camera/menu_lang dicabut.
    # v58: v57 tetap frame drop belasan FPS (median 21,0, bin 400-500 19,9 vs
    # v52 29,1/29,6; GPU tidak jenuh). Audit entri APK v52 vs v57: hanya
    # manifest/libmain/signature yang beda (shell, launch.txt, patch identik),
    # jadi delta tersisa seluruhnya di libmain rebuild (sisa UI angka rata
    # kiri/row wrap/toast mutex/diet v54 + revert manual kernel/gfx yang belum
    # tentu persis v48 + rebuild itu sendiri). V58 = LIBMAIN_OVERRIDE libmain
    # persis v48 + shell sekarang: konfirmasi sekaligus build playable.
    # v59: v58 FPS enak (median combat 27,6, bin 400-500 27,2, drop 20-30;
    # v57 rebuild 21,0/19,9, GPU tidak jenuh -- frame guest terlambat lewat
    # ambang vblank). Audit rebuild: toolchain sama, delta fungsi panas kecil;
    # sisa tersangka = revert manual kernel/gfx + sisa UI v49-v54, belum
    # terbukti satu pun. Jadi SATU fitur saja dikembalikan tanpa rebuild:
    # HUD transparan murah = patch biner libmain v48 (work/v59-libmain,
    # sha256 133e9886...): alpha panel HUD 0xa5->0 (0x2ef7d2c movk) + alpha
    # chip horizontal 0x1c->0 (0x2ef7f2c), total 6 byte beda, teks/graph sama
    # persis v48 tanpa shadow. LIBMAIN_OVERRIDE menunjuk file itu. Partikel
    # api/burn: drop di draws>700 (fps 23,9, render CPU 31,6 ms, pass CPU
    # 19,5 ms) = biaya per-draw CPU + overdraw blended 2x; menyerangnya butuh
    # perubahan gfx di libmain rebuild (jalur yang masih lambat), jadi tidak
    # dicampur ke v59 supaya tanpa regresi -- kandidat berikutnya sesudah
    # akar rebuild ketemu.
    # v60: v59 FPS enak (perf median 29,6) tapi outline kotak masih ada +
    # angka HUD vertikal masih rata kanan. Patch biner libmain v59
    # (work/v60-libmain, sha256 09006743...), 8 instruksi: alpha outline
    # normal 0x2d->0 (0x2ef7d9c; outline kuning edit posisi tetap), basis
    # nilai s10=xl+pad (0x2ef80fc), label_w bukan value_w (0x2ef8170),
    # vx=s10+label_w di s14 (0x2ef8188/819c), ekor v2 sesudah nilai:
    # CalcTextSize(v,fs) (0x2ef81c4/81d8) + x=vx+lebar v (0x2ef81e8).
    # Tanpa rebuild; source overlay.cpp sudah mencerminkan perilaku ini.
    # v61: drop burn/api (Nelliel v58/v59). Audit perf: draws>700 fps 23,9
    # (v58) / 27,3 (v59 rute beda), render CPU 30-32 ms, pass 18-20 ms,
    # scene GPU combat 17-22 ms + window ~6 ms, busy 73-88%, scene submit
    # spread 0 + first-submit lag 15-20 ms = CPU mencatat seluruh scene dulu
    # baru GPU jalan (serial), bukan GPU jenuh murni. SATU perubahan gfx:
    # RECOMP_EARLY_FLUSH_DRAWS 0->384 di launch env (knob lama di libmain
    # v48/v60, tanpa rebuild yang terbukti lambat v53-v57, tanpa potong
    # visual). Libmain = patch v60 persis via LIBMAIN_OVERRIDE.
    # v66 BUILD KONTROL REBUILD (audit zero-copy langkah 1): libmain dibangun
    # ulang dari source sekarang (v57 + mirror overlay v59/v60 transparan/
    # angka kiri; hanya overlay.cpp recompile, sha256 53c5e8bb...) TANPA
    # perubahan perilaku baru, env launch persis v62 (POST_CACHE=0, async 3,
    # early flush 0, fence 1). Satu variabel vs v62: libmain rebuild vs
    # patch biner v60. Wajib setara v62 di HP (draws>50/400-500 ~29,4,
    # draws>700 tidak lebih buruk dari 23,0 pada draws sebanding, tanpa
    # freeze/force-close Pantai Tropis). Gagal = akar regresi rebuild
    # v53-v57 dicari dulu, langkah recording/zero-copy berhenti.
    # v67 AKAR REGRESI REBUILD: tes HP v66 Nelliel lebih parah + nyendat
    # (perf draws>50 fps 22,2 vs v62 29,4/v65 29,4; render/pass CPU sama,
    # frame 45,2 vs 34,1 ms, fence busy ~42% wall, first-submit lag ~31 ms
    # = frame terlambat kuantisasi vblank, pola v53-v57). Diff simbol
    # libmain v48 vs v66: hanya 41 simbol berubah ukuran; fungsi fiber
    # kernel tidak persis v48. Disassembly: v48 memanggil fiber_unregister
    # sebelum pthread_exit di 5 jalur strand mati (fiber_park finalize,
    # kernel_fiber_dead_exit, Return/Switch/Attach zombie); revert manual
    # v53 menghapusnya, jadi fiber_list/hash membengkak selamanya (log v66
    # fiblive == fibers dibuat, 185.020 di frame 2710, ~68/frame) dan walk
    # di bawah flock (thread_kill_strands scan fiber_list penuh,
    # fiber_kill_at_locked rantai hash, finalize unregister) makin mahal
    # sepanjang sesi. V67 = v66 + fiber_unregister dipulihkan persis di 5
    # jalur itu (struct tetap slab tidak dipakai ulang, recycling/lost-wake
    # tetap mati, env persis v62/v66). Kernel test 800.903 checks 0 failed,
    # hanya kernel.c recompile. Tes: Pantai Tropis + combat burn karakter
    # baju biru 2x Penuh vs v62 (29,4; >700 23,0; low1 20,6), cek fiblive
    # di gpu mem kini jauh di bawah fibers, freeze/force-close/nyendat.
    # v68 INSTRUMENTASI RECORDING (audit zero-copy langkah 2): tes HP v67 Nelliel
    # peningkatan dikit + nyendat; perf draws>50 fps 29,7 (v62/v65 29,4, v66 22,2),
    # 400-500 29,6, 500-700 28,8, >700 25,6 (draws median 864 vs v62 924/23,0),
    # low1 22,4; fiblive 5-7 vs fibers 234 ribu = akar regresi rebuild sembuh,
    # rebuild netral/lebih baik. Nyendat sisa = burn pass CPU 18,9 ms. V68 =
    # v67 + RECOMP_RECORD_STATS=1: pass_ms dipecah record-tail (bounds/mix,
    # uniform fill) vs issue/flush + counter pipe/vp/sc/storage/uniform push-sama/
    # sampler bind-sama per frame, 1 baris/dtk. Diagnostik saja.
    # v69 PREFILTER BOUNDS (audit zero-copy langkah 3): tes HP v68 draws>700
    # fps 25,2 (draws median 886), record 18,19 ms = bounds 16,77 + uniform
    # 0,92, issue 2,32; fence busy median 59% wall (maks 72%), scene GPU
    # 17,5 ms -- nyendat mirip GPU 100% tapi frame terlambat oleh CPU bounds.
    # Di Penuh bounds hanya bisa memasang alpha-scissor box untuk kandidat
    # ketat + scissor_ok, tapi vertex program CPU dijalankan untuk semua draw
    # blended termasuk partikel burn depth-tested yang hasilnya dibuang.
    # V69 menerapkan semua gate murah kandidat/scissor sebelum bounds (kecuali
    # w/area yang butuh bounds); mixed Pintar + overdraw counter jalur lama
    # persis. RECORD_STATS tetap 1 untuk membuktikan bounds runtuh. Visual sama.
    # v70 EARLY FLUSH 256: tes HP v69 bounds terbukti runtuh (draws>700
    # record 1,72 ms bounds 0,09 vs v68 18,19/16,77; pass 4,06 vs 19,59;
    # render 15,9 vs 32,8) tapi fps burn 24,8 di draws median 837 belum
    # naik dari v68 25,2/886 -- bottleneck pindah ke serial first-submit
    # lag 14,3 ms + GPU busy 24,3 ms (scene 18,6 + window 5,0, 58% wall).
    # Nelliel: mungkin bukan burn saja, efek lain juga drop. SATU variabel
    # env: RECOMP_EARLY_FLUSH_DRAWS 0->256, libmain persis v69 tanpa
    # rebuild, RECORD_STATS tetap 1. Visual sama.
    # v71: tes HP v70 masih nyendat. Perf draws>700 fps 26,4 (draws median
    # 768, lebih ringan dari v69 837) dan 500-700 fps 28,5 (draws 595 vs
    # 562), tapi low1 >50 turun 22,9->20,5 dan frame_max median naik.
    # Fence detik berat (frames<28): scene GPU 21,9 vs v69 18,5 ms, busy
    # 27,2 vs 23,9, window 4,0 vs 4,9, lag 16,6 vs 15,2, spread 17,4 vs
    # 18,9 -- early flush 256 membayar split tile Mali lebih besar dari
    # overlap yang dihemat. GUGUR, kembali 0 (basis v69). SATU variabel
    # baru vs v69: RECORD_STATS 1->0 (diagnostik per-draw clock/counter
    # mati; bounds sudah terbukti runtuh, audit window kandidat 1).
    # Libmain persis v69, visual sama.
    # v72 UPDATE BESAR (log v71: draws>700 fps 25,0 draws 900 render CPU
    # 16,2 ms = pass 4,07 vfetch 3,45 shader 2,52 setup 1,92 bind 1,15
    # vbuf 0,96; detik <28fps GPU busy 23,6 scene 17,7 window 5,5 lag
    # 15,0 spread 19,5 GPU 57% wall; bukan shader compile/upload):
    # 1) RECOMP_CPU_LEAN=15: depthf dari field PipeEntry (predicate lama
    #    usse_get(content-hash) = decode sampah; depthless tetap OFF),
    #    setup tanpa zeroing ganda/secondary kosong/loop sa 256, issue
    #    compare uniform ekor-dulu + partial sampler/storage bind,
    #    hud_layout guard. Pixel-identik by construction.
    # 2) RECOMP_OVERLAY_FUSE=1: overlay (HUD/tombol/menu) digambar di
    #    render pass CAS yang sama, bukan pass LOAD/STORE swapchain
    #    kedua (~20 MB trafik tile/present di Mali). Draw data/urutan/
    #    blending sama; jalur non-CAS-direct fallback pass lama.
    # RAM fiber TIDAK disentuh: recycling tersangka force-close v49-51,
    # split-Cpu kandidat terpisah; overlap throttle-under-lock juga
    # kandidat terpisah (race fence). Early flush tetap 0 (gugur),
    # RECORD_STATS 0, POST_CACHE 0, queue 4/3, visual/setting sama.
    # v75 RAM PLATEAU (tes HP v74: frame drop minim membaik -- 2x Penuh
    # framegen OFF draws>700 fps 29,60 (n=16, draws median 814) vs v72 25,4;
    # framegen 2x output median 60,4 base 29,9; tanpa assert/crash. Render/
    # overlap/framegen TIDAK disentuh. RAM masih naik: RSS 1045,8 MB f1334 ->
    # 1402,8 MB f6538 (+357 MB/2,93 mnt = 121,7 MB/mnt), fibers created
    # 284->320.650 (~109 rb/mnt) tapi fiblive hanya 3-32 (strand TIDAK jalan
    # terus; fibers = kumulatif inkarnasi, fibslabs 1->314 = struct mati
    # tertahan), fibrecy=0, views 1,0->100,6 MB tanpa eviction, textures
    # 157->212 MB melandai (cap 512), heap_top datar):
    # 1) Strand pool (RECOMP_STRAND_POOL=1, 0=perilaku lama): wait_cv +
    #    CbSleeper yang dulu bocor per host strand kini dipool saat thread
    #    exit (pthread_key destructor) dan dipakai strand berikutnya;
    #    sleeper hanya bila unregistered, cond hanya saat exit (semua wait
    #    loop predikat, broadcast basi = spurious wake).
    # 2) Struct Fiber 192->96 B: flag uint8, name interned (cap 512, nama
    #    penuh utuh), cv dipool di bawah flock saat unregister (bukan
    #    recycling struct -- identitas + 5 unregister v67 persis v74,
    #    cross-thread restart tetap dilarang). Slope slab sisa ~96 B/
    #    inkarnasi, linear tapi separuh.
    # 3) Idle release tiap present (RECOMP_TARGET_AUX_IDLE_FRAMES=600,
    #    0=off): aux target (fetch_copy/snap/lo/mv) + view tex idle >600
    #    frame dilepas, identitas dipertahankan, dibuat ulang saat perlu
    #    (semua jalur kreasi key-on-null; view_entry/mip_view diajari null).
    #    Colour/own_depth di 4x idle (2400): download ke guest dulu,
    #    get_target recreate + cpu_dirty re-upload. Bukan display base,
    #    bukan scene_entry, bukan yang ada readback pending.
    # 4) purge heap tiap mem-log tick (mallopt M_PURGE, padanan
    #    malloc_trim di bionic; RECOMP_MEM_TRIM=1, 0=off),
    #    delta RSS + ms di baris gpu mem.
    # 5) Instrumentasi fibpath restart,clone_cross,clone_unparked,init,
    #    attach + auxfreed MB + trim di baris gpu mem: membuktikan jalur
    #    churn mana yang dominan (restart jarang kena vs init per job).
    # Visual/FPS path sama; early flush 0, async 3, POST_CACHE=0,
    # CPU_LEAN=15 OVERLAY_FUSE=1 OVERLAP_THROTTLE=1 FIBER_RESTART=1 tetap.
    # v76 (tes HP v75: FPS enak, RAM slope membaik tapi belum konstan --
    # RSS 1092,5 f1738 -> 1356,5 f3394 -> 1391,2 f5167 -> 1404,4 f6938,
    # slope akhir ~13,4 MB/mnt, level 1,4 GB; fibpath restart 368389,
    # clone 0, init 368392, attach 0, fiblive 3, fibslabs 360): churn =
    # sceFiberInitialize per job. Fix sempit RECOMP_FIBER_INIT_REUSE=1
    # (0=v75): fiber finalize saat never-started / started context-less
    # parked di fiber_park disimpan (cap 64, dead=1 saat cached) dan
    # dihidupkan lagi oleh init di ALAMAT GUEST YANG SAMA dgn entry/arg/
    # name/ctx baru; re-init tanpa finalize atas parked/never-started
    # sama. Running/HLE-blocked/contextful/lintas-alamat = kill+alloc
    # v75 persis. Bukan recycling umum v49; 5 unregister v67 + restart
    # same-thread v74 utuh. fibpath kini +reuse,cached. Idle aux 600->300
    # frame supaya level views turun lebih cepat. Hor+ gepeng (Nelliel):
    # window_aspect_widen("window") membaca win_pw/ph yang baru diisi
    # present loop -- kamera yang dibuat sebelum present pertama menyimpan
    # aspect native (k=1) lalu present men-stretch = gepeng tanpa POV.
    # Fix: seed pixel size sebelum game thread + update di
    # PIXEL_SIZE_CHANGED + log "aspect hook: k ..." + opsi eksplisit
    # 21:9 Hor+ di launcher (k konstan 1,322, bar tipis atas-bawah di
    # layar 20:9, tanpa stretch/crop). Default tetap Asli 16:9.
    rebuilt = os.environ.get("LIBMAIN_OVERRIDE") or os.path.join(
        ROOT, "library", "decrypted", "PCSE00787", "recomp",
        "android-arm64-v8a", "libmain.so")
    if not os.path.isfile(rebuilt):
        raise SystemExit("libmain.so hasil rebuild tidak ada: " + rebuilt)
    # v145 guard: stamp libmain harus cocok versi APK (v144 memaket libmain
    # v143 lama karena path beda folder; log HP stamp importer143).
    _stamp = b"build: importer196-test vc245"
    if _stamp not in open(rebuilt, "rb").read():
        raise SystemExit("libmain stamp tidak cocok %r di %s" % (_stamp, rebuilt))
    # Guard crash equip DLC vc204: hook terdaftar di pack.toml tapi
    # generated recomp lama tidak memanggilnya (senran_dlc_chunk_present
    # hilang dari game_part8.c) -> present Chunk12.bin tidak disetel.
    # Build wajib gagal bila ada HOOKS yang tidak dipanggil generated.
    _hooks_check = subprocess.run(
        [sys.executable, os.path.join(
            ROOT, "nativ-SP", "runtime", "tests",
            "hooks_generated_check.py")],
        capture_output=True, text=True)
    if _hooks_check.returncode != 0:
        raise SystemExit("hooks_generated_check gagal, libmain/generated "
                         "basi:\n" + _hooks_check.stdout + _hooks_check.stderr)
    shutil.copyfile(rebuilt, os.path.join(WORK, "libmain.so"))
    # v156: libSDL3 + shim driver TIDAK lagi dari export lama. SDL dibangun
    # ulang toolchain dengan patch 0002 (terima driver non-conformant
    # malisx2/PanVK conformance 0.0.0.0); shim dibangun dari source driver/
    # (systemDeviceName untuk rekomendasi per GPU). Marker wajib ada supaya
    # APK tidak diam-diam memaket library lama seperti libmain v144.
    _sdl_src = os.path.join(TOOLCHAIN, "arm64-v8a", "SDL3", "lib", "libSDL3.so")
    if not os.path.isfile(_sdl_src):
        raise SystemExit("libSDL3 toolchain tidak ada: " + _sdl_src)
    if b"Nativ v156: accepting non-conformant Vulkan driver" not in open(_sdl_src, "rb").read():
        raise SystemExit("libSDL3 toolchain belum terpatch v156 (jalankan setup-toolchain.sh): " + _sdl_src)
    _strip = os.path.join(TOOLCHAIN, "ndk", "toolchains", "llvm", "prebuilt",
                          "linux-x86_64", "bin", "llvm-strip")
    run([_strip, "--strip-debug", "-o", os.path.join(WORK, "libSDL3.so"), _sdl_src])
    _driver_work = os.path.join(WORK, "driver-build")
    run(["bash", os.path.join(ROOT, "nativ-SP", "runtime", "platform", "android",
                              "driver", "build.sh"), TOOLCHAIN, _driver_work])
    _shim = os.path.join(_driver_work, "build", "libnativ_vulkan.so")
    if b"systemDeviceName" not in open(_shim, "rb").read():
        raise SystemExit("libnativ_vulkan hasil rebuild tanpa systemDeviceName v156: " + _shim)
    shutil.copyfile(_shim, os.path.join(WORK, "libnativ_vulkan.so"))
    for _hook in ("libmain_hook.so", "libhook_impl.so"):
        shutil.copyfile(os.path.join(_driver_work, "build", "adrenotools", "src", "hook", _hook),
                        os.path.join(WORK, _hook))
    print("v156 libs: libSDL3 terpatch + libnativ_vulkan rebuild (bukan export lama)")
    # v2 launch env: clock realtime (RECOMP_CLOCK=fixed hanya untuk test headless;
    # di HP membuat speed ~2x di menu dan mengacaukan pacing audio), present mailbox
    # (vsync/FIFO menahan queue GPU), 2 frame in flight, buffer audio lebih longgar.
    # Render scale/kualitas visual tidak diubah (tetap 1x, FXAA/sharpen/shadow v1).
    launch_path = os.path.join(WORK, "assets", "nativ", "launch.txt")
    with open(launch_path) as f:
        diag_off = ("RECOMP_CLOCK", "RECOMP_HITCH_LOG", "RECOMP_STALL_PROF",
                    # v14 revisi jalur dasar: diagnostik per-pass/per-draw/per-thread
                    # dimatikan (parser presence-based sudah diperbaiki, tapi barisnya
                    # dibuang total supaya tidak ada yang menyala diam-diam)
                    "RECOMP_GPU_PASS_COUNT", "RECOMP_FB_BLEND_LOG", "RECOMP_LDST_LOG",
                    "RECOMP_SHADOW_LOG", "RECOMP_GFX_ASYNC_STATS", "RECOMP_WAIT_STATS",
                    # next-update (fix gpu record absen vc199/vc200): RECORD_STATS
                    # ikut dibuang dari launch bawaan dan TIDAK ditambah lagi di
                    # bawah -- env apa pun (termasuk =0 warisan v72) mengalahkan
                    # toggle Diagnostik hitch di record_stats_on(), jadi baris
                    # "gpu record" + merge-cand tidak pernah keluar walau diag ON.
                    # Tanpa env: diag ON = record stats ON, diag OFF = OFF.
                    "RECOMP_RECORD_STATS",
                    "RECOMP_AUDIO_PAD_LOG", "RECOMP_LOG_IMPORTS")
        launch = [l.rstrip("\n") for l in f if not any(k in l for k in diag_off)]
    launch += [
        # v47: RECOMP_PRESENT_MODE dilepas; present_mode tersimpan berlaku
        # (default mailbox ditulis NativActivity bila belum ada).
        "env RECOMP_FRAMES_IN_FLIGHT=2",
        "env RECOMP_AUDIO_QUEUE=2",
        "env RECOMP_AUDIO_FRAMES=512",
        # v82 Native 60 (default setting stays 30): the guest paces itself to
        # 30 fps in its present busy-wait, so vblank caps alone never gave 60
        # unique frames. The pack hook senran_swap (packs/PCSE00787/hooks.c,
        # built into libmain) sets the guest swap interval 0 at effective 60
        # (present target 60) and back to 1 at 30/movie fallback; delta60 is
        # elapsed-time, frame_dt IHOOKS retime the 1/30 s steps. Hitch/stall
        # logging removed above: per-draw timers + log writes cost CPU.
        "env RECOMP_FRAME_RATES=30,45,60,90,120",  # vc217: Native 90/120 experimental (90 host-paced 11.111 ms like 45, 120 on the 120 Hz vblank grid; panel Hz caps unique frames displayed, movie fallback 30, default tetap 30)
        "env RECOMP_VBLANK_MULTI_SWAP=1",
        "env RECOMP_MOVIE_30=1",   # v82 Native 60: movie/cutscene decoder fallback ke 30 (hysteresis display.c); default frame_rate tetap 30
        "env RECOMP_GPU_ASYNC_THREADS=3",   # v65: async kembali basis v62; v64 async2 gugur (draws>700 fps 21,8 vs v62 23,0, draws median sebanding 939 vs 924). Riwayat v64: v63 async 3->5 GUGUR di HP (Nelliel: lebih parah + nyendat; perf draws>50 fps 29,4->27,1, 400-500 29,4->27,9, 500-700 28,0->26,0, frame_max median 46->54 ms, low1 20,6->17,2; draws>700 23,0->23,5 tidak membaik berarti). Worker ekstra berebut core dengan guest/render. SATU variabel vs v62: 3->2 (arah berlawanan; build shader sudah warm dari cache, build_ms ~2 ms, 2 worker tetap async). POST_CACHE=0 dipertahankan, libmain patch v60 persis, tanpa rebuild.
        # v4 (prinsip GoW vitart, tanpa menyalin kode -- repo itu tanpa lisensi root):
        # FIFO di HP (mailbox di Mali bisa out-of-order/flicker; itu juga default Android
        # nativ-SP yang v2/v3 timpa), 3 frame in flight seperti swapchain FIFO GoW
        # (min 3 image, 2 slot), aniso 1 eksplisit, dan pass-count diagnostik tile GPU.
        # Kode: CAS present difusi (tanpa blit full-window) dan hash LDST satu-pass.
        # v47: RECOMP_ANISO dilepas; anisotropy tersimpan berlaku (default Android 1).
        # v5: FIFO+3 v4 terbukti lebih buruk di HP Nelliel (median 19,1 fps, winlock/
        # present naik) jadi present kembali mailbox+2 seperti v3 (terbaik terbukti).
        # Kode: FRAGCOLOR copy coalescing (gabung copy berurutan yang extent-nya tidak
        # disentuh draw antaranya; pass-count v4 sampai 83 fragcolor copy/frame).
        # FB_BLEND_LOG: diagnosis kenapa tidak ada program FRAGCOLOR Senran yang
        # terklasifikasi blend-unit (0 baris "reads the framebuffer and" di log v4).
        # v6: op 23 = OP_KILL (alpha test), bukan blend equation. Klasifikasi
        # blend-unit sekarang menerima KILL bila predikatnya tidak bergantung warna
        # framebuffer, dan mengenali alpha SOP2 Senran sat(src_a^2 + dst_a^2)
        # (kelas ADD_ASQ/LERP_ASQ, faktor alpha ONE|SRC_ALPHA / DST_ALPHA), jadi
        # draw FRAGCOLOR efek tidak lagi membayar copy target + pass split
        # (v5 sampai 125,90 fragcolor copy/frame). Kill switch bila visual rusak:
        # RECOMP_FB_BLEND_KILL=0 (perilaku v5) / RECOMP_GPU_NO_ADDITIVE=1 (semua copy).
        # Landscape selalu saat game dibuka (SDL menimpa orientasi manifest).
        "env SDL_ORIENTATIONS=LandscapeLeft LandscapeRight",
        # v7: v6 terbukti membaik (pass 128,57 -> ~2,5/frame, fragcolor copy hilang) tetapi
        # drop saat banyak musuh tersisa di vbuf 10,4 ms: ~205 window LDST 64 KB/frame
        # di-hash+disalin+di-upload penuh padahal palette tulang hanya beberapa KB dan
        # sisanya nol. Kode: hanya extent nonzero (+margin 256 B) yang di-hash/disalin/
        # di-upload, panjang window draw = extent (bacaan di luarnya = nol guest yang
        # terbukti), cache reuse 32 -> 512, hash 4 lane. Kill switch RECOMP_LDST_TRIM=0.
        # Audio patah saat drop: delay A/V 72 ms ditambal silence tiap buffer 5,3 ms
        # (2674 insert, 28,5 dtk silence di log v6). Kode: silence hanya bila delay naik,
        # bukan karena antrean terkuras; margin pacing adaptif +satu periode frame
        # (maks 120 ms) saat periode flip >40 ms. Kill switch RECOMP_AUDIO_PAD_TOPUP=1 /
        # RECOMP_AUDIO_ADAPT=0. LDST_LOG: statistik extent untuk log uji berikutnya.
        # v8: v7 regresi di HP Nelliel (drop median 12,4 fps, underruns audio 4 -> 817,
        # suara lebih bagus v6; extent LDST rata-rata 65,4 KB dari 64 KB = trim tidak
        # menghemat apa pun). Audio dikembalikan persis v6 sebagai default (top-up
        # silence nyala, margin adaptif mati; eksperimen v7 opt-in lewat
        # RECOMP_AUDIO_PAD_TOPUP=0 / RECOMP_AUDIO_ADAPT=1). LDST: trim mati default,
        # hash rotate-xor+splitmix (tanpa multiply per 8 byte), memo cache, dan ring
        # transfer (vertex/index/LDST) tetap terpetakan selama batch (unmap sekali di
        # flush, bukan per draw; RECOMP_RING_PERSIST_MAP=0 = perilaku lama). Probe BDA/
        # AHardwareBuffer/memory types dicatat di log untuk keputusan arena satu-salinan
        # berikutnya (SDL_GPU tidak mengekspos bufferDeviceAddress/external-memory,
        # jadi arena belum bisa aman di v8). Worker shader/pipeline dipin ke core
        # kecil (cpu_capacity) bila ada. Setting visual sama.
        "env RECOMP_AUDIO_PAD_TOPUP=1",
        "env RECOMP_AUDIO_ADAPT=0",
        "env RECOMP_LDST_TRIM=0",
        # v9 (target: lebih ringan dari Vita3K resmi 28-31 fps di scene combat Nelliel,
        # shadow+tekstur benar): LDST exact-size ala prinsip uniform Vita3K, implementasi
        # sendiri dari metadata GXP -- window palette m_Matrix[128] vec4 = 2 KB, bukan
        # 64 KB buta yang di-hash/disalin/di-upload per draw (vbuf 10,4 ms di v6).
        # RECOMP_LDST_EXACT=0 = window 64 KB lama. Shadow default asli Vita 1 tap
        # (diatur NativActivity dari Pengaturan; soft PCF 16x v1-v8 tersangka bug
        # shadow + beban fragment Mali), shadow TIDAK dimatikan. SHADOW_LOG: satu
        # baris per program shadowMap (unit/tap/tekstur/blend) untuk diagnosis.
        # HUD menampilkan frame ms di samping FPS; opsi 60 fps tetap eksperimental
        # untuk membuktikan headroom, default 30. Audio v6, mailbox+2, landscape,
        # alpha-squared blend dipertahankan. Visual Seimbang: render 1x FXAA+sharpen.
        "env RECOMP_LDST_EXACT=1",
        # Diagnostik GPU busy v9 (RECOMP_GPU_FENCE_STATS) DIMATIKAN di v10: v9
        # sudah mengukur GPU busy ~19,3 ms/frame drop, util 23%, inflight 0 (GPU
        # kelaparan, bukan antre), jadi biayanya (command buffer kosong + fence
        # per submit + polling 100 us) tidak lagi sebanding. Log v10 cukup dari
        # aq/wait/pass/pipe-switch/place/time-spin/shadow di bawah.
        # v10 (analisis device-test9: drop<15 frame 80,83 ms, render CPU 15,66,
        # present 2,08, residual ~60 ms guest CPU/spin/contention, cpu_game 52%
        # dari 8 core, sceKernelGetProcessTimeLow 573,8 juta call spin):
        # - Thread placement (thread_place.c): aq_worker, window/present, dan
        #   guest thread mask tunggal Vita (CpuFunc 0x10000, GpuFunc 0x20000)
        #   masing-masing big core sendiri via cpu_capacity; build worker tetap
        #   little. Kill switch RECOMP_THREAD_PLACE=0/_AQ=0/_GUEST=0/_WINDOW=0.
        # - Spin GetProcessTimeLow dijinakkan: yield setelah 4096 call/2 ms dari
        #   thread yang sama, nilai jam tetap dibaca saat return (semantik utuh).
        #   Kill switch RECOMP_TIME_SPIN=0, sleep opt-in RECOMP_TIME_SPIN_SLEEP_US.
        # - Shadow akar: target_view menerima tekstur F32/F32M (0x12/0x13) di atas
        #   surface depth float (bukan D16/S8D24) sebagai depth view mode 2 tanpa
        #   kuantisasi, swizzle RRR1; sebelumnya jatuh ke guest memory basi.
        #   Shadow default tetap asli Vita 1 tap, visual Seimbang tidak diturunkan.
        # - Instrumentasi: aq drain wait + waitstats per thread (CPU%/wait/lock)
        #   + pipe-switch counter (ikut pass-count) + log place/time-spin/shadow.
        # v11 (uji v10: shadow benar, drop<15 median 6,95 fps/145 ms vs v9
        # 12,35/80,8; render CPU turun 15,7->9,2 ms tapi residual tunggu guest
        # 133 ms): callback per-thread (scan nobjs kuadratik hilang), HLE fast
        # path tanpa host_lock global, spin jam sleep token-bucket, guest
        # multi-core dipin big set bersama. Fence stats DINYALAKAN lagi dengan
        # mark window terpisah: ukur GPU busy/util/inflight + biaya post
        # FXAA/CAS 1906x1080 (dugaan Nelliel) vs scene. Early flush opt-in
        # RECOMP_EARLY_FLUSH_DRAWS (default off). Shadow F32/audio v6/mailbox+2/
        # landscape/Seimbang dipertahankan.
        "env RECOMP_GPU_FENCE_STATS=1",
        # RECOMP_RECORD_STATS sengaja TIDAK di-set (lihat diag_off di atas):
        # toggle Diagnostik hitch yang menentukan, sama pola HITCH/WAIT_STATS.
        "env RECOMP_CPU_LEAN=15",   # v72 CPU per-draw lean (bitmask, 0=v71)
        "env RECOMP_CPU_LEAN2=1",   # v83 cache getenv/settings per-draw + shadow hash (0=v82)
        "env RECOMP_CPU_SETUP_MEMO=1",   # v86 tabel setup/key precompute di decode (0=walk GXP lama per draw)
        "env RECOMP_FXAA_TEXELFETCH=1",   # v86 tap tetangga FXAA texelFetch grid persis (0=filtered lama)
        "env RECOMP_CAS_DONT_CARE=1",   # v86 CAS full-cover LOADOP_DONT_CARE (0=CLEAR lama; pillar tetap CLEAR)
        "env RECOMP_CAS_QUAD=0",   # vc239: CAS quad branchless vc238 engage 100% gameplay tapi bin sebanding FPS lebih rendah (300-449: 42,7 vs 44,3) -> ditolak, kembali 9-tap vc237; jangan nyalakan lagi tanpa bukti fence window
        "env RECOMP_SHADOW_IDENT_VIEW=1",   # v89 view depth identitas shadow (0=view umum v88)
        # v91 (bukti v90 2x Pintar Native60: guest 49,9 window 45,2 GPU busy
        # 17,45ms scene 13,35 window 4,1, shadow pipe used 3826 fallback 0;
        # 1.5x: guest 52,4 window 46,4 GPU 14,4 scene 10,5 window 4,0 76%,
        # pacing waits 6,49ms dropped 574, CAS dontcare cuma 34/7799, aspect
        # 4 transisi, shadow ident 3931 skala 3x3 -- layar flicker + tekstur
        # flicker masih ada): (A) bind memo negatif target_view (scan
        # target/depth dilewati utk deskriptor terbukti tak overlap; freshness
        # get_texture tetap per bind, jadi bukan sumber tekstur basi);
        # (B) present grid absolut (slot anchor+k*period, bukan
        # last_submit+period-1ms yg fasenya drift ikut jitter) + snap rect
        # Hor+ <1px ke full persis supaya CAS DONT_CARE aktif di 1.5x
        # (letterbox dx 247,1 tak pernah snap); (C) shadow ident skala ganjil
        # 3x3 (1.5x) dimatikan default sbg bisect tekstur flicker -- view
        # umum menulis texel identik, ident 1x/2x dipertahankan.
        # Kill-switch: RECOMP_BIND_MEMO=0, RECOMP_PRESENT_GRID=0,
        # RECOMP_SHADOW_IDENT_ODD=1 (kembalikan ident 1.5x spt v90).
        # Invarian: mailbox+2, async 3, early flush 0, POST_CACHE 0,
        # CAS_QUAD 0, Native45+framegen matrix, opacity 5%, label/Henshin,
        # kredit Artoria Pendragon, Maksimal tanpa potongan visual.
        "env RECOMP_BIND_MEMO=1",   # v91 memo negatif bind (0=scan v90 tiap bind)
        "env RECOMP_PRESENT_GRID=0",   # v96: grid OFF tetap (v93 black screen/FPS turun, jangan nyalakan lagi)
        "env RECOMP_PRESENT_MARGIN_US=-1000",   # v96: margin 0 v95 REGRESI di HP Nelliel (dropped 8,0%->12,2%, gap guest-window -3,85->-6,5, skill >700 41,3/41,0->40,0/38,2, interval>20ms 37,5%) -- menahan submit justru membuat frame guest ter-supersede mailbox. Kembali -1000us persis v92/v94, grid tetap OFF. Pass skill v95 5,92ms vs v94 3,85 (rute beda): v96 hoist invariant issue_draws + merge-evidence digate RECORD_STATS, output identik, tanpa potong visual. Fallback v94 lalu v92.
        "env RECOMP_SHADOW_IDENT_ODD=0",   # v91 ident shadow 3x3 off (1=v90)
        "env RECOMP_FETCH_DONT_CARE=1",   # v86 fetch copy full-rect DONT_CARE (0=LOAD lama; rect sempit tetap LOAD)
        "env RECOMP_TEX_BUDGET_TRIM=1",   # v86 sesudah upload evict LRU tak tersentuh frame ini ke <=90% budget (0=admission saja)
        "env RECOMP_VPCK_F16U8_PACK=1",   # v83 VPCK F16->U8 PackUnorm4x8 (0=jalur lama)
        "env RECOMP_OVERLAY_FUSE=1",
        "env RECOMP_OVERLAP_THROTTLE=1",   # v73 soft throttle wait di luar gfx_lock (0=v72)
        "env RECOMP_FIBER_RESTART=1",
        "env RECOMP_STRAND_POOL=1",   # v75 pool wait_cv/CbSleeper per strand (0=bocor spt v74)
        "env RECOMP_MEM_TRIM=1",   # v75 mallopt M_PURGE tiap mem tick (0=off)
        "env RECOMP_FIBER_INIT_REUSE=1",   # v76 revival fiber alamat sama (0=v75 slab+thread per init)
        "env RECOMP_TARGET_AUX_IDLE_FRAMES=90",   # v78 RAM: idle view/aux/depth-preload lepas ~3dtk,   # v76: 600->180 frame (view 31,8MB dilepas ~6dtk, bukan 20)   # v75 idle aux/view release, colour di 2400 (0=off)   # v73 context-less fiber restart in-place, RAM tidak naik terus (0=clone v72)   # v72 CAS+overlay satu pass (0=v71 dua pass)   # v68: split pass_ms record vs issue + counter state SDL, 1 baris/dtk "gpu record:"; diagnostik saja, visual sama   # v66: fence kembali 1 = env persis v62 (v65 fence0 median setara v62, low1 lebih buruk 19,1 vs 20,6, burn bin lebih ringan; tidak terbukti untung, GPU HUD/metrik kembali). Riwayat v65 SATU variabel vs v62: matikan command buffer kosong+fence mark scene/present/window+polling 100us. Fetch hanya ~1,6/frame di log v64, jadi FETCH_BBOX_THREADS dilewati sesuai audit. Visual game sama; baris GPU HUD bisa fallback/- dan metrik fence hilang sementara, perf CSV tetap ada.
        # v12 (uji v11: playable, drop 20-25 fps frame 42,6 ms draws 421 render 8,84
        # drawpath 8,62 pass 2,20; GPU busy drop 18,3 ms util 43% inflight 0,
        # first-submit lag 25,8 ms = GPU kelaparan menunggu CPU; stuck loading putih
        # setelah tutorial +-70 dtk present 29,7 fps 9 draws, LoadThread/CRI FS idle):
        # - EARLY_FLUSH_DRAWS=128: scene panjang disubmit per 128 draw supaya GPU
        #   kerja paralel selagi CPU merekam sisanya (draw 421 -> ~3 split/frame).
        #   Biaya: tiap split store+load colour/depth di tile GPU Mali + memutus
        #   FRAGCOLOR coalescing di batasnya; batch ber-HUD/motion/debug tidak
        #   di-split (di mode Hor+ batch scene ber-HUD, jadi flush ini praktis hanya
        #   aktif di aspek native). Kill switch RECOMP_EARLY_FLUSH_DRAWS=0.
        # - STALL_DUMP=15: watchdog diagnostik loading. Semantik main.c: dump
        #   TANPA SYARAT tiap 15 dtk walau sehat (bukan hanya saat stall): header +
        #   register main + per-thread lr/register/stack + mutex/wait + hitungan
        #   SignalSema/SetEvent/BeginScene/EndScene + summary thread, kira-kira
        #   100-300 baris/dump. Diterima untuk v12 karena stuck +-70 dtk memberi
        #   ~4 dump yang menunjukkan LoadThread/CRI menunggu apa; cabut/naikkan
        #   interval setelah loading terdiagnosis. Bukan RECOMP_CLOCK=fixed.
        # - LOG_IMPORTS sceIoOpen/Pread/Read: pola match substring (main.c), satu
        #   baris per call (args, hasil, lr, waktu, durasi) untuk melihat request
        #   load sampai ke CRI/FS atau tidak. Aman: pread hanya 905 total sesi v11;
        #   substring juga menangkap varian *Async bila game memanggilnya.
        # - Hor+ (pack.toml: aspect IHOOKS hanya 2 situs konstruktor kamera
        #   0x81220a20/0x81220a9a, situs efek screen-space 0x8105e54e TIDAK aktif):
        #   ASPECT_HOOK/HUD_DRAWS mengulang RUN_ENV pack di launch env (pola sama
        #   seperti FRAME_RATES/VBLANK di atas). Default aspect_ratio tetap native
        #   (k=1, hook no-op, tanpa stretch/crop); Hor+ opt-in dari Pengaturan.
        #   HUD_LOG=1 hanya uji pertama: hud_classify mencatat SATU BARIS PER DRAW
        #   scene tampil, tapi hanya bila k>=1,01 (mode Hor+); di native tidak
        #   mencatat apa pun. Jadi jangan ukur FPS Hor+ dengan ini menyala --
        #   log banjir + biaya per draw; matikan setelah klasifikasi HUD terbukti.
        # Audio v6, mailbox+2, shadow F32, Seimbang dipertahankan.
        "env RECOMP_ASPECT_HOOK=1",
        "env RECOMP_HUD_DRAWS=2d",
        "env RECOMP_HUD_LAYOUT=frame",   # v78: 2D one centred native frame
        "env RECOMP_HUD_NATIVE_ONLY=none",   # v80: everything Hor+ wide (title/menu/HP/compass), movie native FIT per frame slot
        # v13: 2x Pintar mixed-res delta layer (2D/efek 1x, 3D 2x; dipilih dari
        # Pengaturan Render/preset, env di NativActivity), GPU YUV conversion
        # title/movie, framegen 30->60 eksperimental default off, preset
        # Maksimal tanpa pangkas, HUD GPU persen. Overdraw counter log untuk
        # mengukur area kandidat 2D per frame di uji pertama.
        # v14 (regresi v13 terukur: heavy median 23,6 vs 27,3 fps v11, 1x combat
        # 26,1 vs 28,3; session.prev.log 124 MB dgn 1.114.547 baris hud:): semua
        # diagnostik v12/v13 DIMATIKAN eksplisit. EARLY_FLUSH 128 memecah pass
        # (store/load tile Mali + backpressure), HUD_LOG per draw di Hor+,
        # STALL_DUMP unconditional tiap 15 dtk, LOG_IMPORTS per io, OVERDRAW_LOG
        # memaksa clip_bounds per blended draw walau mode Penuh. Fence stats
        # TETAP (HUD GPU%, sudah ada sejak v11). Parser =0 diperbaiki di runtime
        # (HUD_LOG/STALL_DUMP dulu presence-based: =0 malah tetap/busy-loop).
        "env RECOMP_EARLY_FLUSH_DRAWS=0",   # v70 SATU variabel vs v69: bounds runtuh 16,77->0,09 ms (record 18,19->1,72, pass 19,59->4,06, render 32,8->15,9 di draws>700) tapi fps burn 24,8 (draws 837) belum naik: first-submit lag 14,3 ms + GPU busy 24,3 ms (scene 18,6+window 5,0) serial melewati ambang 33 ms. Flush per 256 draw memulai GPU lebih awal selagi CPU mencatat sisa; libmain persis v69, RECORD_STATS tetap 1. Beda dari v61 (384 gugur saat record masih ~20 ms): kini recording murah, yang dikejar overlap. Biaya split tile tetap risiko; ukur scene GPU/fps/nyendat.
        "env RECOMP_POST_CACHE=0",   # v62 SATU perubahan baru vs v60: CAS+Smart Enhance langsung ke swapchain, tanpa blit full-screen ekstra dari represent-cache tiap frame baru. Log v61: cache-hits hanya ~5% presents (re-present sudah dibatasi 10 Hz sejak v43), 95% frame membayar CAS-ke-cache + blit 1906x1080. Piksel identik, visual tidak berubah. Knob sudah ada di libmain v48/v60, tanpa rebuild.   # v61: burn/api draws>700 render CPU 31,6 ms + scene GPU 17-22 ms jalan bergantian (spread 0, first-submit lag ~20 ms); submit paruh pertama scene lebih awal supaya GPU jalan selagi CPU mencatat sisanya. Ambang 384 = maks ~1 split ekstra di 700-900 draws (total flush ~3/frame, di bawah hard cap queue 4; 128 ala v12 = 5-6 flush, risiko blokir tengah frame v32). Urutan draw/attachment/visual sama persis; biaya = 1x store+load tile per split. Knob sudah ada di libmain v48/v60, tanpa rebuild.
        "env RECOMP_STALL_DUMP=10",   # v15: watchdog hanya dump saat stall loading sungguhan (kriteria main.c)
        "env RECOMP_HUD_LOG=0",
        "env RECOMP_OVERDRAW_LOG=0",
        "env RECOMP_SCENE_QUEUE=4",   # v34: hard cap flushes; ingame ~2,1 scene/frame = ~2 frame, no mid-frame block (v32 stutter); v33 cap6 let title (1 scene/frame) run 6 frame ahead: latency 206 ms, window 9 mark/s, busy inflated 100%
        "env RECOMP_SCENE_QUEUE_SOFT=3",
        # v40: RECOMP_PRESENT_HOLD_MAX=1 (v39) DICABUT -- flicker beberapa scene di
        # mode Emulator: hold 1 + mailbox membuang image antrean belum scanout,
        # kadens 1/2/3 refresh tidak rata. Kembali hold swap-interval 2 ala v38;
        # press latch v39 dipertahankan (sebagian perbaikan delay tetap).
        "env RECOMP_GPU_TEX_BUDGET_MB=256",   # v78 RAM: working set terukur 210MB, cap 256 cegah cache membengkak tanpa potong visual,
        # v42 RAM: frame history F5 debug (~90 MiB + 1 blit/present) mati di Android;
        # ring diet 32/4/8/16 MiB (dari 64/16/32/64, total ring 288->~104 MiB GPU+transfer);
        # soft texcache pengaman 32 MiB. Smart Enhance + CAS represent-cache di kode post.c.
        "env RECOMP_FRAME_HISTORY=0",
        "env RECOMP_VRING_MB=32",
        "env RECOMP_IRING_MB=4",
        "env RECOMP_WRING_MB=8",
        "env RECOMP_TRING_MB=8",   # v78 RAM: staging upload tekstur, upload combat median 0,
        "env RECOMP_SOFT_TEXCACHE_MB=16",   # v78 RAM: cache software fallback jarang dipakai,
        "env RECOMP_LOG_TOUCH=1",   # v40 diagnostics: panel contact changes (small volume), proves tap-during-loading or its absence   # v40: RSS v39 naik 1262->2825 MB sesi ~15 mnt (RAM HUD 89-91%); cache tekstur default 1024 MB tak dibatasi launcher, BC terdekode RGBA8 di Mali. 512 = separuh; pantau peringatan thrash di log
        # v34: soft throttle at present boundary drains backlog to <3 scene/frame-boundary, title cannot run ahead
        # v36: memori terbatas (shader LRU cap 4096, pipeline-cache rotate >12 MiB,
        # log mem 60 dtk, guard alokasi), Pintar precedence (setting in-game menang
        # atas env Setup), scissor Penuh kembali gate pre-v35, FIT Asli tepat 16:9
        # tengah (dw1920 dx240 di 2400x1080, Hor+ tidak berubah), switch A/B RP
        # RECOMP_RP_VTSTMSK/FPI/U8_EPI (default scope v35). Semua default di kode;
        # env launch tidak berubah dari v35.
        # v35 (uji v34: enak/stabil ingame, title tetap 100% scene 32,7 ms vs v32 24,2 ms):
        # queue hard4/soft3 dipertahankan persis. Shader: eksklusi RelaxedPrecision v33
        # (VTSTMSK/FPI dst + epilogue U8 highp) dicabut, kembali scope v32 yang terbukti
        # 24,2 ms/89% di title; cap F16 65504 tetap (anti flip inf). 2x Pintar: dst factor
        # 6..9 diterima (gerbang yang menolak 52 draw blended title/13,5 layar, candidate
        # 0,00 terus) + counter rej_blend func/src/dst terpisah; Pintar tetap opt-in,
        # Penuh/Maksimal tidak berubah. Tersangka crash v29/v30 tetap mati.
        # v27 (uji v26: mendingan tapi GPU 90-100% di title 2x scene ~41 ms/65 draws dan
        # transformasi scene 30-38 ms; R32/fuse v25 terbukti aktif, window/post ~5-8 ms):
        # - RECOMP_RELAXED_ARITH=1: aritmetika fragment yang hasilnya disimpan F16/C10
        #   jalan RelaxedPrecision (mediump Mali, seperti variabel F16 Vita3K), bukan F32
        #   penuh; koordinat/destinasi F32/SMP/LDST tetap highp, nilai tersimpan tetap
        #   truncasi F16 eksak. Visual/Maksimal tidak dipangkas (aniso Maksimal tetap 16).
        # - RECOMP_GPU_F16_COMPACT=1: konversi float->half integer ringkas tanpa
        #   PackHalf2x16/select (hasil truncasi sama persis, terverifikasi 2 jt nilai).
        # - Kode: OpSelect vec4 rrep v25 kini kondisi vec4 bool dan OpPhi SMP dinamis
        #   menunjuk predecessor asli sesudah branch sRGB v26 (spirv-val kini lolos;
        #   sebelumnya SPIR-V tidak valid walau Mali menoleransi).
        # - Counter: PASS_COUNT (pass split/FRAGCOLOR per 60 present) + OVERDRAW_LOG
        #   (blended screen/frame; clip_bounds-nya sudah jalan untuk alpha-scissor v17,
        #   jadi ini hanya mencetak) supaya tersangka berikutnya terukur di log Nelliel.
        "env RECOMP_RELAXED_ARITH=1",   # v32: RP arith F16/C10 v28 (terbukti ingame) nyala lagi; U8 dst dicabut dari kondisi di kode (v29 tersangka)
        "env RECOMP_GPU_F16=native",   # v32: pack F16 native PackHalf2x16 tanpa mask/select (rounding +-1 half-ulp, bukan bit-exact truncasi)
        # v44 FINAL (FPS, supersede upload v44 sebelumnya; perf 19:51 median 29,7,
        # <28 11%, skill scene 37-49 ms overdraw blended 2x Penuh): rantai konversi
        # shader dipangkas tanpa potong visual. F16_PAIR: pack/unpack/store/load F16
        # per pasangan lane (SMP/VMAD/VNMAD/VDP/VPCK/iterator/preload/epilogue),
        # bit-identik. F16_SAT: pack native = FClamp +-65504 + PackHalf (cap v33
        # diperluas ke inf; ~15 op/lane -> 4). FMA: VMAD/VDP/VDUAL satu Fma
        # (single-rounding, +-1 ulp). SOP2 scalar: /255 -> *1/255, clamp select ->
        # FClamp, UnpackUnorm4x8 asli (SOP2_VEC tetap 0, tersangka v29/v30).
        # Log diet: vo/ev/addcont 80% log sesi v43 (fprintf jalur audio/input);
        # VO_LOG/FIBER/FIOS/EVFDBG mati, input ev ring-only, addcont cache 5 dtk.
        # Fence/gpu mem/post/stall tetap nyala untuk ukur hasil di HP.
        "env RECOMP_F16_PAIR=1",
        "env RECOMP_F16_SAT=1",
        "env RECOMP_FMA=1",
        "env RECOMP_U8_EPI_VEC=1",   # v32: epilogue U8 UnpackUnorm4x8, terpisah dari SOP2 vec v30 tersangka
        "env RECOMP_GPU_F16_COMPACT=1",
        "env RECOMP_GPU_PASS_COUNT=0",   # v33: diagnostics off, cut render-thread CPU
        "env RECOMP_RAME_CENSUS=0",   # census rame counter-only; vc235 APK tes terupload berisi =1 (launch.txt di APK), source dikembalikan =0 sesudah upload supaya build biasa mati
        "env RECOMP_OVERDRAW_LOG=0",   # v33: no per-blended-draw clip_bounds cost
        # v28 (uji v27 title 2x: 1,00 pass/frame, split ~0 -> BUKAN pass-split;
        # 52/55 draw blended, overdraw 13,5-13,9 screen/frame, scene 37,7 ms =
        # 93% busy, GPU 100%, latency 120 ms. Dominan = kerja fragment blended):
        # - Shader: fclamp/konversi lane/FNegate ikut RelaxedPrecision di bawah
        #   kontrak F16/C10 v27; rrep sRGB branch uniform (bukan vec4 select tiap
        #   sample); sample tanpa operand Bias saat bias uniform 0.
        # - Segmen depthless: segmen yang semua draw-nya depth ALWAYS + tanpa
        #   depth write + tanpa stencil tidak memasang attachment depth sama
        #   sekali (tekstur depth tak disentuh; bukan diet DONT_CARE v17).
        # - Blit FRAGCOLOR load DONT_CARE (rect ditimpa penuh).
        # Visual/Maksimal tidak dipangkas.
        "env RECOMP_DEPTHLESS_SEG=0",   # v31 bisect: run-splitting v29 tersangka crash ingame
        # v30 (uji v29 title 2x GPU masih 100%, scene 38 ms, depthless-seg sudah
        # ~1 seg/frame): akar = kerja fragment blended 13,5 screen/frame.
        # - LERP single-run: program LERP_* yang terbukti struktural satu SOP2
        #   src_a*src+(1-src_a)*dst tidak lagi menjalankan seluruh program 2x;
        #   alpha 1-K = faktor src_a SOP2 itu sendiri (log "lerp single-run").
        # - SOP2/SOP2M/SOP3 + epilogue U8 vec4: unpack/pack/faktor satu op vec4,
        #   byte/255 jadi FMul 1/255 (kelas +-1 LSB RelaxedPrecision v29).
        # Visual/Maksimal tidak dipangkas. DS store DONT_CARE sengaja TIDAK:
        # scene berikut bisa force-load/sampling DS yang sama (bug v17).
        "env RECOMP_LERP_SINGLE=0",   # v31 bisect off
        "env RECOMP_SOP2_VEC=0",   # v31 bisect off
        "env RECOMP_RELAXED_PRECISION=1",   # v16: RelaxedPrecision hanya metadata <4 byte
        "env RECOMP_SIGNAL_SPURIOUS_MS=0",   # v19: rescue/spurious wake DIMATIKAN permanen (v17/v18 crash packet!=NULL)
        "env RECOMP_ALPHA_SCISSOR=1",   # v17 pilihan GPU 1: quad bbox scissor
        "env RECOMP_STALL_WORDS=81826b30,81826b38,81826b40,81826b48,81826b50,81826b58",   # v18: load/deploy flag words di stall dump saja, tanpa biaya watch per host call
        "env RECOMP_FIBER_ATTACH_LOG=0",
        # v23 (samakan Vita3K/firmware, implementasi sendiri): satu strand pemilik
        # eksekusi per guest Thread (token dipegang selama HLE block, pindah hanya di
        # FiberRun/Return/Switch/Attach), slot scheduler per strand, signal satu
        # pending bool (wake tepat satu waiter terdaftar, send saat pending =
        # ALREADY_SENT), TLS 0x41 fiber berjalan + 0x43 per strand, evf holder/mode/
        # attr validation. Scheduler Vita (RECOMP_SCHED=vita, 3 core) DIUJI di mesin:
        # nav 2400 frame/90 dtk vs 17700/30 dtk tanpa scheduler (RR=0 dan quantum
        # 1 ms juga runtuh) -- strict-priority scheduler memutus perf, jadi env launch
        # tetap OFF dan semantik token/slot yang dipakai. Stall dump: range kata
        # guest ult/deploy + evf/exec/signal pc. Tanpa wake buatan/hack eventflag.
        "env RECOMP_SCHED=off",
        "env RECOMP_STALL_RANGE=818269b8,70",
        # v23 NGS/bank-unload (hipotesis: voice pl18/pl19 tidak pernah stopped):
        # Kill/KeyOff/Play/Pause/Resume kini serial dgn SystemUpdate (kill tak bisa
        # menghapus finishing callback yang baru due), keyoff+pause tetap mencapai
        # stopped+finished sekali, release envelope dibatasi 10 dtk, replay membersihkan
        # finishing lama. Debug ringkas TANPA spam v13: VO_LOG=2 hanya keyoff/kill/
        # finished/end/released semua player voice, hard cap 3000 baris di kode;
        # LOG_FIBER rate-limit di kode (200 pertama + tiap 5000); LOG_FIOS hanya
        # resolve yang berubah. RECOMP_NGS_DEBUG SENGAJA tidak dinyalakan: ia mencetak
        # params tiap Play + ringkasan voice tiap 300 update = spam battle.
        "env RECOMP_NGS_VO_LOG=0",   # v44 FINAL: 10311 baris vo/sesi v43 di jalur audio; ring ngs_trans tetap untuk stall dump
        "env RECOMP_LOG_FIBER=0",   # v44 FINAL log diet (parser =0 kini benar-benar off)
        "env RECOMP_LOG_FIOS=0",   # v44 FINAL log diet (parser =0 kini benar-benar off)
        # v24: hipotesis NGS v23 gugur di HP (semua voice stopped, DeployThread
        # started=0, deploy pending 3, gate byte 1, gate game lolos -> dispatch
        # ready-queue libult hilang). Fix utama: monitor eksklusif ARM64 asli
        # (ldxr/stxr, ldxp/stxp, ldxrb/stxrb, ldxrh/stxrh) menggantikan CAS-by-value
        # yang buta ABA pada pair NBQueue3 {count,tagged-head} libult; drop logis
        # (HLE/park) tetap dihormati + clrex. Plus fix strand kernel (clone fiber
        # tidak mewarisi host_strand mati, gate/identity mencatat strand asli,
        # exec_clear fiber-first, sched owner fiber-first). EVFDBG=1: tracer
        # bounded CEventFlag::Init (ring 2048 coalescing + counter per uid,
        # dump di stall watchdog) TANPA bit forcing/wake buatan.
        "env RECOMP_EVFDBG=0",   # v44 FINAL: loading terbukti sejak v24; tracer evf mati
        # v26 title 2x GPU 100% (log v25: scene 44,8 ms, 55 draws, window/post cuma
        # ~0,9 ms/frame): akar = srgb_fixup menghitung 6 pow() per texture sample
        # tanpa syarat lalu select; kini branch uniform dec/enc, tekstur biasa lewat
        # bit-exact tanpa pow, kurva sRGB asli utuh bila bit nyala. Queue scene
        # 10 -> 3 (latency/window fps). Counter post tiap 300 present + view
        # R32/RGBA32F di baris fence 1 dtk supaya aktivasi v25 terbukti di log.
        # Maksimal/visual tidak dipangkas; LDREX v24 + tekstur v21 dipertahankan.
        # v25 GPU >1x (loading LDREX v24 + tekstur v21 dipertahankan; Maksimal
        # tetap 2x Penuh/FXAA penuh/sharpen/aniso16/shadow asli): view shadow
        # F32 RRR1 kini R32_FLOAT (4 B/texel, bukan RGBA32F 16) dengan ekspansi
        # channel eksak di shader konsumen (tex_rrep), fallback RGBA32F bila
        # format/swizzle tidak cocok; present-copy digabung FXAA (scene -> slot
        # gtex lewat FXAA, present melewati pass FXAA ke aa_tex; bukan raw sRGB,
        # bukan framegen); mix_box/mix_area slot batch di-reset (scissor basi);
        # counter view R32/RGBA32F + post fused di log. Tanpa env baru.
        # v20 (log v19: tidak crash, stuck loading; DeployThread started=0, dua worker
        # parkir WaitSignal, WaitSignal 179312 vs SendSignal 179310 selisih 2 = nol wake
        # spurious; instrumentasi 200 baris pertama habis sebelum transisi): semantik
        # signal diperketat -- pending tidak dicuri strand fiber lain dari tid yang sama,
        # directed wake yang strand-nya sudah pergi diarahkan ulang ke waiter terdaftar,
        # fence seq-cst di batas WaitSignal/SendSignal (SVC firmware = barrier, registrasi
        # idle libult harus terlihat produser). Stall dump: ring 256 event signal
        # TERAKHIR (send/wait-park/wait-ret + tid/strand/lr) + stall words 8 (wa[4] v19
        # memotong b50/b58 termasuk deploy-done). Tanpa wake buatan, tanpa hack bit.
        # v14 revisi (1,5x + CPU HUD + HUD ringan + jalur dasar secepat v11):
        # Render 1,5x = RECOMP_RENDER_SCALE=1.5 dari Pengaturan (1440x816,
        # framegen boleh; auto-off mulai 2x; Maksimal tetap 2x Penuh). CPU HUD =
        # proses game % dari total core (CLOCK_PROCESS_CPUTIME_ID), bukan
        # /proc/stat. HUD teks/layout/graph 2 Hz, sensor hanya row aktif,
        # fence stats hanya saat row GPU HUD tampil. Diagnostik lama
        # (pass-count/blend/ldst/shadow/async/wait/audio-pad) dibuang di atas.
        # Title 2x (movie+logo, overdraw 2 layar blended) = kasus uji wajib.
        # (RECOMP_LOG_IMPORTS dihapus total: tidak ada baris env-nya.)
        # 2x Pintar v14: kandidat HUD diizinkan (mix_box dihitung ulang sesudah
        # hud_layout), ambang area 0,25 -> 0,02 layar, grup hanya jalan bila
        # untung (saving > 1,2x biaya seed+composite), counter alasan penolakan
        # 1 baris/detik hanya saat Pintar aktif. Loading: registry CB sleeper
        # (wake callback tidak hilang saat publish tertimpa fiber) + watchdog
        # dump hanya saat io beku & tanda stall sama (env di atas tetap 0).
        # v15 (uji v14: regresi v13 sembuh; perf 1,5x drop 20-27 median 25,1 fps
        # = v11 1x; GPU busy drop 26,6 ms = scene 18,7 + window/post 7,5;
        # loading putih tetap stuck >6,1 dtk terekam vs Vita3K 2,6 dtk):
        # - Post FXAA/CAS/blend: matematika warna/luma mediump (FP16 Mali,
        #   UV tetap highp; algoritma sama, sumber 8-bit) menyerang window 7,5 ms.
        # - kernel_cb_sleep (DelayThreadCB) kini terdaftar di registry CB
        #   sleeper v14; sebelumnya wake callback-nya bisa hilang bila fiber
        #   thread yang sama terdaftar (cb_wake fallback slot hanya bila
        #   registry kosong). Kandidat loading, belum terbukti akar.
        # - Watchdog STALL_DUMP=10 dinyalakan dengan kriteria baru: io beku +
        #   draws/frame <40 + signature main sama, 2 interval beruntun; dump
        #   menyertakan ring 32 io terakhir (fd/off/size/hasil/lr).
    ]
    # Guard anti-regresi gpu record: launch.txt tidak boleh memuat
    # RECOMP_RECORD_STATS sama sekali (env mengalahkan toggle Diagnostik).
    assert not any("RECOMP_RECORD_STATS" in l for l in launch), \
        "RECOMP_RECORD_STATS bocor ke launch.txt -- gpu record akan absen lagi"
    with open(launch_path, "w") as f:
        f.write("\n".join(launch) + "\n")
    info = dict(line.split(" ", 1) for line in data_txt.strip().splitlines())
    with open(os.path.join(WORK, "assets", "nativ", "data.txt"), "w") as f:
        f.write("mode importer\n")
        f.write(f"id {info['id']}\n")
        f.write("file PKG + work.bin\n")
        f.write(f"bytes {info['bytes']}\n")

    # Atribusi/lisensi komponen open-source yang tertanam.
    shutil.copyfile(os.path.join(ROOT, "nativ-SP", "LICENSE"),
                    os.path.join(WORK, "assets", "licenses", "project-nativ-gpl-2.0.txt"))
    shutil.copyfile(os.path.join(ROOT, "nativ-SP", "THIRD_PARTY.md"),
                    os.path.join(WORK, "assets", "licenses", "third-party.md"))
    # v102: Cubeb (ISC) + Speex resampler notices
    shutil.copyfile(os.path.join(ROOT, "nativ-SP", "third_party", "cubeb", "LICENSE"),
                    os.path.join(WORK, "assets", "licenses", "cubeb-license.txt"))
    shutil.copyfile(os.path.join(ROOT, "nativ-SP", "third_party", "cubeb", "README.md"),
                    os.path.join(WORK, "assets", "licenses", "cubeb-readme.md"))
    with open(os.path.join(WORK, "assets", "licenses", "importer-notice.txt"), "w") as f:
        f.write(
            "APK importer PKG Senran Kagura: Estival Versus (PCSE00787 v1.00).\n"
            "APK ini tidak berisi data game. Game diimport dari PKG + work.bin milik pemain.\n"
            "Patch Bahasa Indonesia (menu LANGUAGE) mengubah file game terimport di perangkat "
            "dan bisa dikembalikan ke English; paket patch hanya berisi delta teks.\n\n"
            "Runtime/recompiler: Project Nativ / nativ-SP (GPL-2.0-or-later), "
            "https://github.com/Luufen/nativ-SP\n"
            "Importer PKG/PFS/SELF ditulis baru berdasarkan format yang didokumentasikan "
            "nativ-SP decrypt/vitadecrypt (port dari Vita3K packages, GPL-2.0-or-later; "
            "psvpfstools/psvpfsparser untuk PFS; pkg2zip untuk format PKG).\n"
            "Prinsip uniform exact-size terinspirasi Vita3K resmi (GPL-2.0, "
            "https://github.com/Vita3K/Vita3K); implementasi v9 ditulis sendiri dari "
            "metadata GXP, tidak ada kode Vita3K yang disalin. Runtime turunan ini "
            "tetap GPL-2.0-or-later; source nativ-SP + patch Senran tersedia dari "
            "pembuat build ini atas permintaan.\n"
            "Cubeb audio backend (ISC, Mozilla; commit 4274d032355a) dengan Speex resampler; "
            "SDL3 (zlib), FFmpeg decoder (LGPL-2.1-or-later), libadrenotools dan "
            "liblinkernsbypass: lihat file lisensi lain di folder ini dan third-party.md.\n"
        )

    with open(os.path.join(WORK, "AndroidManifest.xml"), "w", encoding="utf-8", newline="\n") as f:
        # v97: INTERNET hanya untuk endpoint upload logs pemilik (HTTPS POST
        # bundle log); tanpa endpoint terkonfigurasi tidak ada trafik keluar.
        manifest = nativ_apk.manifest_text(PACKAGE, LABEL, VERSION_CODE, VERSION_NAME)
        manifest = manifest.replace(
            '<uses-permission android:name="android.permission.VIBRATE" />',
            '<uses-permission android:name="android.permission.VIBRATE" />\n'
            '    <uses-permission android:name="android.permission.INTERNET" />')
        # ADPF/Game Mode: declare the app as a game for OEM game services.
        # game_mode_config.xml does not claim Game Mode support and opts out
        # of OEM downscaling/FPS interventions; the game's own settings stay
        # authoritative and visuals are never lowered silently.
        manifest = manifest.replace(
            '<application android:label=',
            '<application android:appCategory="game" android:label=', 1)
        manifest = manifest.replace(
            'android:extractNativeLibs="true" android:enableOnBackInvokedCallback="false">',
            'android:extractNativeLibs="true" android:enableOnBackInvokedCallback="false">\n'
            '        <meta-data android:name="android.game_mode_config"\n'
            '            android:resource="@xml/game_mode_config" />', 1)
        assert 'android:appCategory="game"' in manifest
        assert 'android.game_mode_config' in manifest
        f.write(manifest)

    aapt2 = os.path.join(BUILD_TOOLS, "aapt2")
    run([aapt2, "compile", "-o", os.path.join(WORK, "res.zip"), "--dir", os.path.join(WORK, "res")])
    base = os.path.join(WORK, "base.apk")
    run([aapt2, "link", "-o", base, "-I", ANDROID_JAR,
         "--manifest", os.path.join(WORK, "AndroidManifest.xml"),
         "-A", os.path.join(WORK, "assets"),
         "--min-sdk-version", "29", "--target-sdk-version", "36",
         "--version-code", str(VERSION_CODE), "--version-name", VERSION_NAME,
         os.path.join(WORK, "res.zip")])

    src_dir = os.path.join(HERE, "src", "org", "projectnativ", "app")
    sources = [os.path.join(src_dir, n) for n in sorted(os.listdir(src_dir)) if n.endswith(".java")]
    cls = os.path.join(WORK, "classes")
    os.makedirs(cls)
    run([os.path.join(JAVA_HOME, "bin", "javac"), "-nowarn", "--release", "11", "-encoding", "UTF-8",
         "-classpath", ANDROID_JAR + os.pathsep + SDL_JAR, "-d", cls] + sources)
    ours = os.path.join(WORK, "ours.jar")
    run([os.path.join(JAVA_HOME, "bin", "jar"), "cf", ours, "-C", cls, "."])
    dex = os.path.join(WORK, "dex")
    os.makedirs(dex)
    run([os.path.join(BUILD_TOOLS, "d8"), "--release", "--min-api", "29",
         "--lib", ANDROID_JAR, "--output", dex, SDL_JAR, ours])

    with zipfile.ZipFile(base, "a", zipfile.ZIP_DEFLATED) as z:
        z.write(os.path.join(dex, "classes.dex"), "classes.dex")
        for lib in libs:
            z.write(lib, "lib/arm64-v8a/" + os.path.basename(lib))

    aligned = os.path.join(WORK, "aligned.apk")
    run([os.path.join(BUILD_TOOLS, "zipalign"), "-f", "-P", "16", "4", base, aligned])
    run([os.path.join(BUILD_TOOLS, "apksigner"), "sign", "--ks", KEYSTORE,
         "--ks-key-alias", nativ_apk.KEY_ALIAS,
         "--ks-pass", "pass:" + nativ_apk.KEY_PASS,
         "--key-pass", "pass:" + nativ_apk.KEY_PASS,
         "--out", OUT_APK, aligned])
    if os.path.exists(OUT_APK + ".idsig"):
        os.remove(OUT_APK + ".idsig")
    run([os.path.join(BUILD_TOOLS, "apksigner"), "verify", "--verbose", OUT_APK])
    run([os.path.join(BUILD_TOOLS, "zipalign"), "-c", "-P", "16", "4", OUT_APK])
    print("OK", OUT_APK, os.path.getsize(OUT_APK), "byte")


if __name__ == "__main__":
    main()
