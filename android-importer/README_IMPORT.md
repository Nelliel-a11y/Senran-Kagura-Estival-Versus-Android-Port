# Senran Kagura: Estival Versus — APK importer PKG

APK ini menjalankan Senran Kagura: Estival Versus **US `PCSE00787` versi 1.00
tanpa DLC** secara native (hasil static recompilation, bukan emulator).
APK-nya sendiri **tidak berisi data game**: game diimport dari PKG dan
`work.bin` milikmu sendiri, didekripsi sekali di HP, lalu sesudah itu
langsung bisa dimainkan setiap kali dibuka.

- File: `senran-kagura-estival-versus-pcse00787-importer.apk`
- Ukuran: 20.379.683 byte
- SHA-256: `d6cfbf6f6eb4a104d7b23a7c9f70e1c1fb0df06bd920ead958d286ad1c38c1ca`
- Package: `local.nativ.pcse00787`, versionCode 2, versionName `1.00-importer1`
- Syarat: Android 10+ (minSdk 29), ARM64, GPU Vulkan (diuji target Mali-G57)

## Cara pakai

1. Siapkan di HP:
   - PKG game dasar US `PCSE00787` v1.00 (sekitar 3,3 GB), dan
   - `work.bin` pasangannya (512 byte).
   Patch/update, DLC, dan PKG region/versi lain ditolak importer.
2. Siapkan ruang kosong sekitar **3,6 GB** untuk hasil import, di luar
   PKG-nya sendiri. Main sambil dicas.
3. Install APK ini. Kalau APK uji sebelumnya sudah terpasang, APK ini bisa
   diinstall menimpanya (package dan tanda tangan sama); data yang sudah
   terimport sebelumnya tetap dipakai.
4. Buka aplikasi, lalu:
   - **1. Pilih file PKG game**
   - **2. Pilih file work.bin**
   - **3. Import dan dekripsi**
5. Tunggu progress sampai selesai. Di mesin build, dekripsi 3,3 GB selesai
   sekitar 35 detik; di HP bisa beberapa menit tergantung storage dan CPU —
   ini perkiraan, bukan janji. Jangan tutup aplikasi selama import.
6. Sesudah selesai muncul tombol **Main**. Import hanya sekali; membuka
   berikutnya langsung ke tombol Main.

Kalau import gagal (misalnya `work.bin` tidak cocok), hasil setengah jadi
dibersihkan otomatis dan kamu bisa memilih file yang benar lalu mengulang.
PKG dan `work.bin` aslimu tidak diubah.

## Pengaturan awal yang disarankan

- Render scale biarkan **1×** (960×544). Runtime tidak mendukung 0,75×.
- Preset default **Seimbang**: kualitas visual sama seperti v1 (render 1×,
  FXAA/sharpen/shadow sama); v2 hanya memperbaiki kode/runtime (present
  mailbox, tidak me-present ulang frame lama, clock realtime, delay audio
  dibatasi). Preset **Performa** di Pengaturan adalah opsi kompromi:
  render tetap 1× tetapi FXAA + sharpen + soft shadow dimatikan.
- Touch control dan gamepad memakai bawaan runtime; tombol Back membuka
  menu dalam game. Menu **Pengaturan** di layar awal berisi pilihan driver
  GPU dan ekspor log/crash report.

## Laporan uji yang diminta

Sesudah mencoba di HP, kabari:

1. Import berhasil? Berapa lama, dan ada pesan error apa?
2. Game tembus logo sampai title/menu? Berapa lama loading-nya?
3. FPS di menu dan gameplay (misi pertama), RAM dan suhu setelah ±10 menit.
4. Artefak grafis/suara, atau crash di titik mana (sertakan screenshot).
5. Save/load bekerja? Touch control dan gamepad (kalau ada) bagaimana?

Kalau crash, ekspor crash report dari **Pengaturan** di layar awal dan
kirim file-nya.

## Isi APK dan lisensi

APK berisi kode game hasil recompilation (`libmain.so`), runtime
Project Nativ/nativ-SP, SDL3, memory image game/modul Sony (`.img`), dan
importer PKG yang ditulis baru. Tidak ada `app0`/asset game di dalamnya;
asset game berasal dari PKG milikmu saat import.

Komponen open-source: Project Nativ / nativ-SP (GPL-2.0-or-later,
https://github.com/Luufen/nativ-SP), SDL3 (zlib), decoder FFmpeg
(LGPL-2.1-or-later), libadrenotools dan liblinkernsbypass. Teks lisensi
dan atribusi ada di dalam APK pada `assets/licenses/`. Format PKG/PFS/SELF
mengikuti dokumentasi pipeline nativ-SP `decrypt/vitadecrypt` (port dari
Vita3K `packages`, GPL-2.0-or-later; psvpfstools/psvpfsparser untuk PFS;
pkg2zip untuk format PKG). Tidak ada kode dari APK J-Stars yang disalin.

## Update v2 (1.00-importer2)

Install APK v2 menimpa v1 **tanpa uninstall** — game hasil import dan save
tetap ada, tidak perlu import ulang. Uji dengan preset Seimbang dulu di
bagian ingame yang sama ±10 menit sambil charging, lalu kabari: logo/menu
lancar atau freeze, FPS ingame, suara masih bug atau tidak, RAM/suhu,
artefak/crash, dan kirim log session + perf terbaru. Bila masih berat,
coba preset Performa dan bandingkan.

## Update v3 (1.00-importer3)

Install APK v3 menimpa v2 **tanpa uninstall** — game hasil import dan save
tetap ada. Audio v2 sudah terfix; v3 fokus drop FPS saat skill/musuh dan
kunci 30 FPS:

- Log fiber combat yang membanjiri session log dimatikan (opt-in saja),
  hitch/stall logging dihapus, worker build shader dikurangi jadi 3.
- **HUD performa gaya GameHub** nyala default: panel kecil semi-transparan
  di kiri atas berisi renderer/GPU, GPU, CPU, RAM, PWR, TMP, FPS, dan
  grafik FPS hijau. Angka dari data asli HP (/proc + sysfs); bila GPU %
  tidak terbaca di Mali, baris GPU menampilkan waktu render (ms), bukan
  persen karangan. Matikan/nyalakan di **Pengaturan** layar awal >
  **HUD performa (gaya GameHub)**, berlaku mulai Main berikutnya.
- **Opsi 60 FPS eksperimental**: default tetap 30 FPS stabil. Untuk mencoba
  60, buka menu dalam game (Back) > Performance/frame rate > 60. V3
  meng-cap tick vblank game dan memberi frame time asli ke langkah 1/30 s
  game. Bila kecepatan game terasa 2x, animasi/physics/audio rusak, atau
  FPS tidak naik, kembali ke 30 dan kabari. Di scene skill/musuh berat FPS
  tetap bisa drop di bawah 30 — 60 membuka cap, bukan menjamin tercapai.

Uji yang diminta: main bagian skill/musuh yang sama di 30 FPS dulu
(preset Seimbang), catat FPS di HUD saat drop, lalu coba 60 FPS di bagian
ringan dan berat; kabari apakah speed normal atau 2x, suara, suhu, dan
kirim log session + perf terbaru.

## Update v4 (1.00-importer4)

Install APK v4 menimpa v3 **tanpa uninstall** — game hasil import dan save
tetap ada. V3 dilaporkan tidak ada peningkatan performa, jadi v4 belajar
dari port God of War Collection Vita (luisxl15; hanya prinsipnya, tidak ada
kode yang disalin karena repo itu tanpa lisensi root):

- Present kembali **FIFO** seperti GoW di HP dan default Android nativ-SP
  (mailbox v2/v3 di Mali bisa out-of-order/flicker), 3 frame in flight.
- Present CAS difusi: tidak ada lagi blit copy full-window sebelum sharpen.
- Window skinning LDST 64 KB dikenali lewat hash satu-pass, bukan salin
  dua kali + bandingkan — item CPU terbesar saat drop skill/musuh.
- Diagnostik pass-count tile GPU nyala untuk log uji berikutnya.

Setting visual tetap sama (preset Seimbang, render 1x). Uji bagian
skill/musuh yang sama di 30 FPS, catat FPS HUD saat drop, perhatikan
flicker/black frame atau pacing aneh, lalu kirim log session + perf.
Performa membaik atau tidak belum terbukti sebelum uji ini.

## Update v5 (1.00-importer5)

Install APK v5 menimpa v4 **tanpa uninstall** — game hasil import dan save
tetap ada. V4 (FIFO) terbukti lebih buruk di HP (median 19,1 FPS), jadi v5:

- Present kembali **mailbox + 2 frame in flight** seperti v3.
- **FRAGCOLOR copy coalescing**: efek skill/musuh bisa memicu 80+ copy
  framebuffer per frame, masing-masing memecah render pass GPU tile Mali.
  Copy berurutan yang wilayahnya tidak disentuh draw antaranya kini digabung
  jadi satu copy dan satu pass.
- **Game selalu landscape** saat dibuka dan saat kembali dari background
  (manifest sensorLandscape + kunci orientasi di activity game + hint SDL).
- Diagnostik klasifikasi blend FRAGCOLOR nyala untuk log uji berikutnya.

Setting visual tetap sama (preset Seimbang, render 1x, HUD GameHub nyala,
opsi 60 FPS eksperimental tetap ada). Uji bagian skill/musuh yang sama di
30 FPS, catat FPS HUD saat drop dan apakah langsung landscape, lalu kirim
log session + perf. Performa membaik atau tidak belum terbukti sebelum uji.

## Update v6 (1.00-importer6)

Install APK v6 menimpa v5 **tanpa uninstall** — game hasil import dan save
tetap ada. V5 masih buruk (median 15,2 FPS; sampai 126 copy framebuffer per
frame saat skill/musuh, masing-masing memecah render pass GPU Mali).
Penyebabnya ketemu: program efek Senran memakai alpha test (instruksi KILL,
"op 23" di log) sehingga ditolak jalur blend hardware, dan alpha efeknya
berbentuk src_a² + dst_a² yang belum dikenali runtime.

V6 memperbaiki klasifikasinya dengan persamaan yang persis sama:

- Alpha test diizinkan di jalur blend hardware bila hasil discard-nya tidak
  bergantung warna framebuffer (dicek per program).
- Alpha src_a² + dst_a² dilakukan blend unit GPU (faktor SRC_ALPHA/
  DST_ALPHA), jadi draw efek tidak lagi menyalin seluruh framebuffer dan
  tidak memecah render pass. Warna dan alpha tidak diubah/dikurangi.
- Setting visual tetap sama: preset Seimbang, render 1x, mailbox,
  landscape, HUD GameHub, opsi 60 FPS eksperimental.

Uji bagian skill/musuh yang sama di 30 FPS, catat FPS HUD saat drop,
perhatikan apakah visual efek sama seperti v5 (tidak lebih terang/gelap,
tidak ada artefak alpha), lalu kirim log session + perf. Performa membaik
atau tidak belum terbukti sebelum uji ini.

## Update v7 (1.00-importer7)

Install APK v7 menimpa v6 **tanpa uninstall** — game hasil import dan save
tetap ada. V6 terbukti membaik (render pass runtuh dari sampai 128,57 jadi
~2,5 per frame, copy framebuffer efek hilang), tetapi masih drop saat banyak
musuh dan suara patah-patah saat frame drop.

Penyebab tersisa dari log v6: tiap frame kerumunan menyalin ~205 window
palette tulang 64 KB penuh (hash + salin + upload), padahal palette-nya hanya
beberapa KB dan sisanya nol; dan delay audio ~72 ms ditambal silence di
hampir tiap buffer suara 5,3 ms (2674 insert silence), yang terdengar
patah-patah.

V7 memperbaikinya tanpa mengubah setting visual:

- Hanya bagian palette yang berisi data yang di-hash/disalin/di-upload;
  bagian nol tidak lagi ikut. Skinning/animasi/model tidak diubah.
- Silence tidak lagi disisipkan hanya karena antrean audio terkuras saat
  frame drop; buffer audio boleh menabung lebih jauh di depan selama drop
  (maks +120 ms, hanya selama drop) supaya suara tidak putus. Di frame rate
  normal perilaku audio sama seperti sebelumnya.
- Setting visual tetap sama: preset Seimbang, render 1x, mailbox,
  landscape, HUD GameHub, opsi 60 FPS eksperimental.

Uji bagian banyak musuh yang sama di 30 FPS, catat FPS HUD saat drop dan
apakah suara masih patah-patah, lalu kirim log session + perf. Performa dan
audio membaik atau tidak belum terbukti sebelum uji ini.

## Update v8 (1.00-importer8)

Install APK v8 menimpa v7 **tanpa uninstall** — game hasil import dan save
tetap ada. V7 terbukti regresi di HP (drop lebih dalam, suara lebih buruk dari
v6, underruns audio 817 vs 4), dan log membuktikan window palette Senran
memang penuh 64 KB sehingga trim v7 tidak menghemat apa pun.

V8 memperbaikinya tanpa mengubah setting visual:

- Audio dikembalikan persis seperti v6 (yang suaranya bagus).
- Trim palette dimatikan; pemeriksaan perubahan palette dibuat lebih murah dan
  buffer vertex/index/palette tidak lagi di-map/unmap tiap draw.
- Worker compile shader dipin ke core kecil supaya tidak mengganggu core
  besar untuk game; log mencatat dukungan BDA/AHardwareBuffer GPU untuk
  optimasi berikutnya.
- Setting visual tetap sama: preset Seimbang, render 1x, mailbox,
  landscape, HUD GameHub, opsi 60 FPS eksperimental.

Uji bagian banyak musuh yang sama di 30 FPS, catat FPS HUD saat drop, apakah
suara kembali seperti v6, dan ada/tidaknya artefak visual, lalu kirim log
session + perf. Performa membaik atau tidak belum terbukti sebelum uji ini.

## Update v9 (1.00-importer9)

Install APK v9 menimpa v8 **tanpa uninstall** — game hasil import dan save
tetap ada. Target v9: lebih ringan dari Vita3K resmi (28–31 FPS di scene
combat Nelliel), shadow dan tekstur benar, tanpa menurunkan visual diam-diam.

Yang berubah:

- Palette tulang (LDST) kini disalin sebesar ukuran aslinya dari metadata
  shader: `m_Matrix[128]` = 2 KB, bukan window buta 64 KB per draw seperti
  v1–v8. Ini prinsip uniform exact-size Vita3K, ditulis sendiri.
- Shadow default **asli Vita** (1 tap seperti game/Vita3K). Soft shadow
  v1–v8 menjalankan fragment shader 16× dan jadi tersangka bug shadow +
  beban GPU. Shadow tidak dimatikan. Opsi lama tetap ada di Pengaturan
  layar awal > Shadow > Lembut, untuk membandingkan.
- HUD GameHub menampilkan frame ms di samping FPS (mis. `30 · 33.3 ms`).
- Tetap: Seimbang render 1x + FXAA + sharpen, audio v6, mailbox, landscape,
  opsi 60 FPS eksperimental (default 30).

Uji scene combat/transformasi/skill yang sama seperti video Vita3K di
Seimbang 30 FPS: catat FPS + frame ms saat drop, apakah shadow sekarang
benar (kirim screenshot pembanding port vs Vita3K bila masih bug), bone/
skinning normal atau meregang, suara seperti v6 atau patah-patah. Lalu
coba 60 FPS di scene yang sama untuk melihat headroom. Kirim log session +
perf. Lebih ringan dari Vita3K atau tidak belum terbukti sebelum uji ini.

## Update v10 (1.00-importer10)

Install APK v10 menimpa v9 **tanpa uninstall** — game hasil import dan save
tetap ada. File: `senran-kagura-estival-versus-pcse00787-importer10.apk`
(20.674.595 byte, SHA-256
`07bced407541ffac62e0ed9025a1b04920e73ff0f56c73deecbe245dd4d8bc94`), sudah
diupload ke folder Drive komz. Target tetap: lebih ringan dari Vita3K,
shadow benar, visual default tidak diturunkan. Belum terbukti sebelum uji HP.

Yang berubah (dari analisis log v9: drop combat frame ~81 ms, render CPU
hanya ~16 ms, sisa ~60 ms CPU guest/spin/rebutan core):

- **Penempatan thread**: worker translasi draw, thread window/present, dan
  thread game yang dipin game ke satu core Vita (CpuFunc/GpuFunc) masing-masing
  dapat big core sendiri (dibaca dari `cpu_capacity`); worker build shader
  tetap di little core. Tidak ada dua thread kritis dipin ke core yang sama.
- **Spin jam dijinakkan**: satu thread memanggil `sceKernelGetProcessTimeLow`
  573,8 juta kali di sesi v9 (~1 core penuh). Sekarang setelah 4.096 panggilan
  dalam 2 ms thread itu yield sekali; nilai jam yang dikembalikan tetap jam
  asli saat return, jadi semantik waktu tidak berubah.
- **Shadow diperbaiki di akar**: shadow map Senran adalah tekstur F32 di atas
  surface depth; sebelumnya jalur itu jatuh ke guest memory yang tidak pernah
  ditulis GPU (depth basi/kosong). Sekarang dibaca sebagai depth view langsung
  dari GPU tanpa kuantisasi. Shadow default tetap asli Vita 1 tap.
- Diagnostik fence GPU v9 dimatikan (sudah terukur: GPU tidak antre, hanya
  kelaparan menunggu CPU); diganti log penempatan thread, spin, antrean draw
  worker, waktu tunggu per thread, dan hitungan ganti pipeline.
- Tetap: Seimbang render 1x + FXAA + sharpen, audio v6, mailbox+2,
  landscape, HUD GameHub, opsi 60 FPS eksperimental (default 30).

Uji scene combat banyak musuh + transformasi + skill yang sama di Seimbang
30 FPS: catat FPS + frame ms HUD saat drop, shadow benar atau masih bug
(screenshot pembanding port vs Vita3K bila masih bug), suara seperti v6 atau
patah, lalu coba 60 FPS untuk headroom. Kirim log session + perf — baris yang
dicari: `place:`, `time-spin:`, `shadow:` (bind harus `depth-view`),
`aq:`, wait stats, `pipe-switch:`, underruns audio.

## Update v11 — callback/HLE/spin/placement + ukur post GPU

V10: shadow benar, performa buruk (drop ±7 FPS). V11 menyerang tunggu
thread guest: scan callback kuadratik dihilangkan, dispatch HLE tanpa lock
global, spin jam tidur token-bucket, thread guest multi-core dipin ke big
core bersama. Fence stats nyala lagi dengan segmen window terpisah supaya
biaya post FXAA/CAS ke 1906×1080 terukur sendiri di log/HUD. Shadow, audio,
landscape, Seimbang tetap.

Uji A/B dugaan resolusi: scene combat sama 60 detik di **Seimbang**, lalu
**Performa** (tanpa FXAA/sharpen, present bilinear seperti Vita3K). Bandingkan
FPS/frame ms HUD. Kirim session + perf log kedua preset.

## Update v12 — loading, Hor+, kontrol sentuh, HUD Performance

Install menimpa v11, jangan uninstall (app0/save tetap). V11 playable bahkan 2x
tetapi drop 20–25 FPS dan stuck loading setelah tutorial. V12: perbaikan
teardown render target + watchdog diagnostik loading, early flush GPU,
opsi Layar Asli 16:9 (default) / Fullscreen Hor+ di Pengaturan (dipakai
mulai Main berikutnya, tanpa stretch/crop), menu kontrol Android touch/
gamepad (opacity, layout, vibrate, sensitivitas analog), dan menu
Performance HUD (toggle, checkbox CPU/GPU/Power/FPS/Graph/RAM/TMP, layout,
drag posisi mode edit, sharpness 0–5).

Uji: lewati tutorial sampai loading berikutnya; combat Seimbang 1x lalu 2x
(1x rekomendasi Mali-G57); Fullscreen Hor+ terpisah; catat FPS/frame ms/GPU
busy HUD, shadow, audio; kirim session + perf log.

## Update v13
- Pengaturan Render: 1x / 2x Penuh / 2x Pintar (3D 2x + efek/tulisan 1x, anti drop combo/skill).
- Preset Maksimal: tanpa pangkas, 2x Penuh, FXAA+sharpen+aniso 16, shadow asli Vita, framegen mati.
- Framegen 30 ke 60 eksperimental di menu Performance/Display, default mati, disarankan 1x, auto-mati di 2x.
- HUD GPU tampil persen + ms kecil.
- Title/movie lebih ringan (konversi YUV di GPU).

## Update v14 — cabut diagnostik regresi, 2x Pintar benar terpicu, wake callback
Install menimpa v13, jangan uninstall (app0/save tetap).
- V13 terbukti regresi (heavy median 23,6 vs 27,3 FPS v11; log 124 MB): diagnostik
  v12/v13 dimatikan (early flush, HUD log per draw, stall dump tiap 15 detik,
  log IO, overdraw counter). HUD GPU persen tetap.
- 2x Pintar v13 tidak pernah terpicu (candidate/groups selalu 0,00 di log):
  draw 2D/HUD kini boleh jadi kandidat, ambang area diturunkan, dan grup hanya
  jalan bila benar menghemat. Di log saat Pintar aktif harus muncul
  `gpu overdraw: ... candidate >0 ... mix groups >0` plus baris `gpu mix-reject`.
- Loading sesudah tutorial: perbaikan wake callback yang bisa hilang saat
  fiber/thread menunggu bersamaan; tidak ada bit eventflag yang dipaksa.
Uji berurutan: (1) 1x scene combat sama seperti v11, catat FPS/GPU% HUD;
(2) 2x Penuh lalu 2x Pintar scene sama; (3) lewati tutorial sampai loading
berikutnya. Kirim session + perf log tiap tahap.

## Update v14 revisi (1.00-importer14, versionCode 16)

- Render: **1x / 1,5x (1440x816) / 2x Penuh / 2x Pintar**. 1,5x di antara
  1x dan 2x; framegen masih boleh di 1,5x (otomatis mati mulai 2x).
  Preset Maksimal tetap 2x Penuh.
- CPU HUD kini CPU proses game (% dari total core; 1 core penuh dari 8
  terbaca ~12,5%), bukan lagi "-" di Android.
- HUD lebih ringan (update 2 Hz, sensor seperlunya, fence hanya saat row
  GPU tampil) dan diagnostik jalur dasar dimatikan supaya 1x kembali
  secepat v11.
- Menu setting: drag di panel untuk scroll + momentum, scrollbar besar,
  HUD tidak menutupi judul/tab saat menu terbuka.
- File: `senran-kagura-estival-versus-pcse00787-importer14.apk`
  20.707.363 byte, SHA-256
  `b904cd0e386ded1e1c28139b6c44ebc884cc82d63e91b40ef9cc660cd870c3e4`.
  Install menimpa versi sebelumnya; app0/save tetap. Belum diuji di HP.

## Update v15 (1.00-importer15, versionCode 17)

- Uji v14: regresi v13 sembuh (perf 1,5x drop 20-27 median 25,1 fps =
  v11 1x), loading putih setelah tutorial masih stuck (Vita3K ~2,6 dtk).
- Post FXAA/CAS/blend warna/luma FP16 (mediump) di Mali, UV tetap highp;
  algoritma dan visual default sama.
- Wake callback DelayThreadCB diperbaiki (registry CB sleeper); watchdog
  stall dump menyala hanya saat loading sungguhan stuck (io beku +
  draws rendah + signature sama 2 interval) dengan ring io terakhir.
- File: `senran-kagura-estival-versus-pcse00787-importer15.apk`
  20.711.459 byte, SHA-256
  `c08338499903969e161ab9fc1a9033eb63ee1bd74703fa46dc08fd3b54538d9c`.
  Install menimpa v14; app0/save tetap, jangan uninstall. Belum diuji HP.

## Update v16 (1.00-importer16, versionCode 18)

- Dibuat seperti jalur Vita3K dari log Nelliel (2x stabil, lolos dialog
  tutorial): cap antrian scene `RECOMP_SCENE_QUEUE=10` (prinsip
  double-buffer, guest tidak antri detik-an di depan present),
  RelaxedPrecision shader hanya untuk data metadata <4 byte
  (F16/C10/U8; koordinat/aritmetika tetap highp), async pipeline
  3 thread + prewarm yang sudah ada dipertahankan.
- Preset baru **Vita3K-like** di Pengaturan: 2x Penuh + present
  bilinear (FXAA/sharpen mati, seperti texture viewport Vita3K),
  aniso 1x, shadow asli Vita, framegen mati. Default Seimbang visual
  tidak diturunkan; preset Maksimal tetap tanpa pangkas.
- Loading: dump attach fiber kini opt-in (tidak lagi print di jalur
  sinkronisasi), stall dump mendaftar semua fiber + signal waiters,
  strand fiber yang sudah finalize tidak resume guest code setelah
  bangun dari HLE wait. Akar loading belum terbukti tanpa log uji.
- File: `senran-kagura-estival-versus-pcse00787-importer16.apk`
  20.711.459 byte, SHA-256
  `8b99e4fe4778370652742b76c834421bdb2e1f94782bf58979c940e3225cf1e5`.
  Install menimpa v15; app0/save tetap, jangan uninstall. Belum diuji HP.

## v17
Install menimpa v16, jangan uninstall (app0/save tetap). Uji: ulangi transisi tutorial, catat durasi white Loading dan apakah hutan/dialog muncul; bila stuck tunggu >=60 detik lalu kirim session log + perf CSV. Bandingkan preset Vita3K-like 2x vs Seimbang.

## v18 hotfix
Install menimpa v17, jangan uninstall (app0/save tetap). V17 crash saat dibuka karena wake spurious berkala membangunkan worker libult antrean kosong (assertion packet != NULL). V18: rescue hanya satu token saat watchdog mendeteksi stall loading + DeployThread belum start. Uji: buka game sampai title/menu dulu, lalu transisi tutorial; bila loading stuck tunggu >=60 detik (rescue arm ~20 detik) lalu kirim session log + perf CSV.

## v19
Install menimpa v18, jangan uninstall (app0/save tetap). V18 crash saat loading: rescue wake memang men-dispatch DeployThread (packet ada), tetapi wake berikutnya tanpa packet memicu assertion packet != NULL di libult. V19: rescue/spurious wake dimatikan permanen; SendSignal mengarahkan wake ke tepat satu strand waiter, WaitSignal tidak pernah return timeout palsu. Urutan file port sama persis Vita3K sampai pl18.awb; deviasi pertama AWB tutorial tidak ditutup karena gate deploy-done tidak lolos. Uji: buka game sampai title/menu, lalu transisi tutorial; bila stuck tunggu >=60 detik lalu kirim session log + perf CSV (log sekarang mencatat SendSignal/WaitSignal CThread).

## v20
Install menimpa v19, jangan uninstall (app0/save tetap). Log v19: tidak crash tetapi stuck loading, DeployThread tidak pernah dispatch, nol wake spurious (WaitSignal-SendSignal=2). V20 memperketat semantik signal: pending signal tidak bisa dicuri strand fiber lain dari thread yang sama, directed wake yang strand-nya sudah pergi diarahkan ulang ke waiter terdaftar, dan batas WaitSignal/SendSignal kini barrier penuh seperti SVC firmware (registrasi idle libult terlihat produser). Stall dump kini memuat ring 256 event signal terakhir + 6 stall words termasuk deploy-done. Tanpa wake buatan, tanpa hack bit. Uji: title/menu, lalu transisi tutorial; bila stuck tunggu >=60 detik lalu kirim session log + perf CSV (ring signal di stall dump menunjukkan signal terakhir sebelum stall).
Catatan v20 final: APK dibangun ulang sesudah tes headless mesin (title frame 750 tercapai, tutorial tidak tercapai karena render software >4 dtk/frame; unit test signal 784 checks lulus) + perluasan alpha bbox scissor exact untuk spike GPU skill. Pakai file Drive final di BUILD_LOG, bukan upload v20 pertama.

## v21
Install menimpa v20, jangan uninstall. Fix tekstur saja (stencil/scissor revert); Nelliel konfirmasi tekstur aman, loading masih stuck.

## v22
Install menimpa v21, jangan uninstall (app0/save tetap). Kandidat akar loading: barrier seq-cst semua HLE sinkronisasi, ordered seq-cst load/store fungsi lock-free, satu handoff owner per Thread + zombie incarnation tidak bisa konsumsi wake/token. Tes mesin: kernel 838/0, Dekker/producer-consumer/zombie lulus, navigasi tutorial sampai Prologue_02. Uji HP: title/menu, tekstur, transisi pasca-tutorial catat durasi white Loading + hutan/dialog muncul atau tidak, FPS/GPU% skill/musuh banyak setting sama v21 (2x di log v21); bila stuck tunggu >=60 detik lalu kirim session log + perf CSV. Loading belum diklaim terfix sebelum tes ini.

## v23
Install menimpa v22, jangan uninstall (app0/save tetap). Build cepat belum uji mesin/HP: semantik satu strand pemilik per Thread + signal satu pending bool + TLS fiber, fix NGS voice stopped/callback/AT9 starvation, debug ringkas (VO_LOG=2 cap 3000, LOG_FIBER rate-limit, LOG_FIOS). Uji: title/menu/tekstur, loading pasca-tutorial (hutan/dialog muncul atau tidak), suara/BGM/dialog terpotong aneh atau tidak; bila stuck tunggu >=60 detik lalu kirim session log + perf CSV. Loading belum diklaim beres.

## v24
Install menimpa v23, jangan uninstall (app0/save tetap). Log v23: semua voice NGS stopped (hipotesis NGS gugur), DeployThread belum pernah start, deploy pending 3, gate byte 1 -- dispatch ready-queue libult hilang. V24 memakai monitor eksklusif ARM64 asli (ldxr/stxr, ldxp/stxp, byte/halfword) menggantikan CAS-by-value yang buta ABA pada antrean libult, plus fix pencatatan strand fiber kernel dan tracer diagnostik RECOMP_EVFDBG=1 untuk CEventFlag::Init (ring bounded + counter, dump saat stall, tanpa wake buatan). File `senran-kagura-estival-versus-pcse00787-importer24.apk` 20.715.555 byte SHA-256 `62da81574a6328f68f00546888ce52ad4740d05fef84b976bec68e0628720902`. Uji: title/menu/tekstur, loading pasca-tutorial (hutan/dialog muncul atau tidak); bila stuck tunggu >=60 detik lalu kirim session log + perf CSV. Loading belum diklaim beres sebelum tes HP ini.

## v25
Install menimpa v24, jangan uninstall (app0/save tetap). Loading v24 sudah tembus di HP Nelliel; v25 fokus beban GPU resolusi di atas 1x tanpa menurunkan visual/Maksimal: view shadow F32 RRR1 memakai R32_FLOAT (fallback RGBA32F, ekspansi channel eksak di shader), present-copy digabung FXAA (CAS tetap, framegen/raw sRGB dikecualikan), reset mix_box/mix_area slot batch, counter view/post di log. File `senran-kagura-estival-versus-pcse00787-importer25.apk` 20.719.651 byte SHA-256 `c95b70913c34ac0fec98771a66a86b3c91c665ca289846f0ab97b3aaae69a3a1`. Uji setting sama di atas 1x (2x bila itu pembanding): loading tetap lolos, shadow benar, tekstur bersih, FXAA/sharpen tampak sama, FPS/GPU% skill/musuh banyak; kirim session log + perf CSV. Perbaikan GPU belum diklaim sebelum tes HP.

## v26
Install menimpa v25, jangan uninstall (app0/save tetap). Tes v25: GPU masih 100% di title render 2x (scene ~44,8 ms, 55 draws, window/post cuma ~0,9 ms/frame, antrean 9-10 frame, latency ~458 ms). Akar: shader menghitung 6 pow() sRGB per texture sample tanpa syarat; v26 branch uniform -- tekstur biasa lewat bit-exact tanpa pow, kurva sRGB asli utuh bila dibutuhkan. Antrean scene 10 -> 3 frame. Counter post tiap 300 present + R32/RGBA32F di baris fence. Visual/Maksimal tidak dipangkas. File `senran-kagura-estival-versus-pcse00787-importer26.apk` 20.719.651 byte SHA-256 `c5eca01677961e6b887df8d6ff865f67bd346675b6234188fe0b0a2409477f6f`. Uji title 2x setting sama: GPU%/FPS title, tekstur/warna sama, loading tetap lolos, shadow benar; kirim session log + perf CSV. Perbaikan GPU belum diklaim sebelum tes HP.

## v27
Install menimpa v26, jangan uninstall (app0/save tetap). Tes v26: mendingan tapi GPU masih 90-100% di title screen dan scene transformasi render 2x (title scene ~41 ms, transformasi 30-38 ms; counter R32/fuse v25 terbukti aktif). V27: aritmetika fragment berdestinasi F16/C10 jalan RelaxedPrecision/mediump (koordinat dan F32 tetap highp, truncasi F16 tetap eksak), konversi float->half ringkas, SPIR-V diperbaiki sampai lolos spirv-val (OpSelect vec4 + predecessor OpPhi SMP dinamis), counter pass-split/FRAGCOLOR dan overdraw dinyalakan di log. Visual/Maksimal tidak dipangkas, aniso Maksimal tetap 16. File `senran-kagura-estival-versus-pcse00787-importer27.apk` 20.711.459 byte SHA-256 `f9605129dfc90113126778231b65c1f452094bdb5c447649a41ba5649d1e3151`. Uji setting 2x sama: title screen GPU%/FPS, transformasi/combat GPU%/FPS, tekstur/warna sama, shadow benar, loading pasca-tutorial tetap lolos; kirim session log + perf CSV. Perbaikan GPU belum diklaim sebelum tes HP.

## v28
Install over v27, jangan uninstall (app0/save tetap). Fix GPU dari bukti log v27: pass-split ternyata ~0 (1,00 pass/frame), dominan overdraw blended title 13,5-13,9 screen/frame, scene 37,7 ms. v28: shader RelaxedPrecision diperluas (fclamp/konversi/FNegate), rrep branch uniform, sample tanpa Bias saat bias 0, segmen depthless untuk layer 2D/efek, blit FRAGCOLOR DONT_CARE. Visual/Maksimal tidak dipangkas. File 20.715.555 byte, SHA-256 7da775d057cccf962ea41c3f431941db96226ac3674dbb0b7dcf9b8726f5d021. Drive: [REDACTED-DRIVE-LINK] Uji 2x title + transform/combat, kirim session log + perf CSV. GPU turun belum terbukti sebelum uji HP.

## v29
Install over v28, jangan uninstall (app0/save tetap). Log v28: title 2x scene 37,7 ms identik v27, depthless-seg hanya 0,005/frame (kriteria all-or-nothing diracuni 3 draw opaque); 1,5x membaik (busy 90->58%). v29: segmen dipecah run depthless/normal (guard <=3 run, depthless >= separuh), RelaxedPrecision ke dst U8 + epilogue warna, sampler 1-level max_lod=0. Visual/Maksimal tidak dipangkas. File 20.715.555 byte, SHA-256 3436dfe54ae428f2505304f8680643b0cebfe43046417323f61f4c9f2af6f086. Drive: [REDACTED-DRIVE-LINK] Uji 2x title + transform/combat, warna sama, shadow benar, loading tembus; kirim session log + perf CSV. GPU turun belum terbukti sebelum uji HP.

## v30
Install over v29, jangan uninstall (app0/save tetap). Log v29: title 2x GPU masih 100% (scene 38-40 ms, overdraw blended 13,5 screen/frame, depthless-seg sudah ~1 seg/frame); gameplay 2x busy 57-74%. v30 menyerang kerja fragment-nya: (1) program efek LERP yang terbukti satu SOP2 src_a*src+(1-src_a)*dst tidak lagi menjalankan seluruh shader 2x — alpha blend diambil langsung dari faktor src_a SOP2 (log "lerp single-run" saat shader dikompilasi); (2) SOP2/SOP2M/SOP3 dan epilogue warna U8 jadi vec4, pembagian /255 jadi perkalian (risiko +-1 LSB seperti v29). DS store DONT_CARE sengaja tidak diambil (risiko bug v17). Visual/Maksimal tidak dipangkas. File 20.719.651 byte, SHA-256 2c0a62aff3ded6b5f87f40ed4c4ffb353ef066dd48023c8ca23ea9e3172f1a32. Drive: [REDACTED-DRIVE-LINK] Uji 2x title + transform/combat GPU%/FPS, warna/alpha efek sama, shadow benar, loading tembus; kirim session log + perf CSV. GPU turun belum terbukti sebelum uji HP.

## v31
Install over v30, jangan uninstall. Bisect crash ingame v30 (freeze+crash sesudah pl19.awb, sebelum pl18; v28 terbukti lolos, v29/v30 belum): depthless run-splitting, lerp single-run, SOP2 vec4, RelaxedPrecision arith dimatikan, sampler max_lod dikembalikan — perilaku v28. File 20.719.651 byte, SHA-256 248786dda66af3e6b9e3a5afcd84930ee6064cf14a0e27cdb7c159b0a1f0e45e. Drive: [REDACTED-DRIVE-LINK] Uji masuk ingame + title/combat, kirim session log + perf CSV.

## v32
Install over v31, jangan uninstall. V31 aman ingame; v32 menyerang biaya fragment title 2x dari baseline v28 tanpa menyalakan tersangka crash v29/v30 (depthless run-split, lerp single, SOP2 vec4 tetap off): RelaxedPrecision aritmetika F16/C10 saja, pack F16 native (rounding +-1 half-ulp), epilogue warna U8 vec4. Target tidak frame drop / GPU <=91%, belum terbukti sebelum uji HP. File 20.723.747 byte, SHA-256 09f2819ae542926532cbbe449cc6909ca01739f5244086b53f9ee08d4d0abeb2. Drive: [REDACTED-DRIVE-LINK] Uji title 2x + transform/combat GPU%/FPS, warna/tekstur sama, shadow benar, ingame aman; kirim session log + perf CSV.

## v33
Install over v32, jangan uninstall. GPU v32 kena fix tetapi stutter/flicker ingame; v33 mempertahankan gain GPU dan menyerang pacing: scene queue 3->6 (cap menghitung flush, bukan frame), diagnostik overdraw/pass-count mati, pack F16 native di-cap 65504 (tidak flip ke inf), RelaxedPrecision tidak lagi menyentuh VTSTMSK/dst FPI/epilogue U8. Target stabil 28-30 fps, drop terburuk 25/26, GPU <=91% — belum terbukti sebelum uji HP. File 20.723.747 byte, SHA-256 1e3f8247c992e9dc2172e1fdaff7bbd737086e4a0fddc7e3c570d65c04aefa8d. Drive: [REDACTED-DRIVE-LINK] Uji title 2x (awal muncul + sesudahnya) dan adegan ingame yang kemarin stutter/flicker: GPU%/FPS, warna sama, shadow benar; kirim session log + perf CSV.

## v34
Install over v33, jangan uninstall. Di v33 GPU terasa berat lagi: ternyata antrean scene 6 membuat title (1 scene/frame) menumpuk 6 frame di depan (latency 206 ms, GPU terbaca 100%), bukan kerja GPU baru. V34 menyeimbangkan: hard cap antrean 4 (~2 frame ingame, tanpa blokir tengah frame seperti v32) + soft throttle 3 di batas present supaya title tidak lari di depan. Gain GPU v32, diagnostik mati, cap F16 dan exclusion flicker v33 dipertahankan. Target GPU <=91%, stabil 28-30 fps, drop terburuk 25/26, tanpa stutter/flicker — belum terbukti sebelum uji HP. File 20.723.747 byte, SHA-256 fa9f89cd6ff35fb1f9755a3d2a016b720f9a36a5cdca9d84b72e6f33cee55437. Drive: [REDACTED-DRIVE-LINK] Uji title 2x awal muncul + sesudahnya dan adegan ingame kemarin: GPU%/FPS, stutter/flicker, warna sama, shadow benar; kirim session log + perf CSV.

## v35
Install over v34, jangan uninstall. V34 enak/stabil tapi title tetap GPU 100% (scene 32,7 ms vs v32 24,2 ms). V35 mempertahankan antrean v34 persis, mencabut eksklusi presisi v33 yang bertepatan dengan naiknya title (kembali ke scope v32; cap F16 anti-inf tetap), dan mengaktifkan 2x Pintar yang selama ini tidak pernah jalan (draw efek title ditolak gerbang blend; sekarang diterima, tetap opt-in — Penuh/Maksimal tidak berubah). Target GPU <=91%, stabil 28-30 fps, drop terburuk 25/26 — belum terbukti sebelum uji HP. File 20.723.747 byte, SHA-256 5c0881554830b855c368cb725ccbee94394aea85f91c085bfe177b41b999e2b3. Drive: [REDACTED-DRIVE-LINK] Uji title 2x Penuh 20 detik lalu 2x Pintar, scene skill ingame, flicker/warna/shadow; kirim session log + perf CSV.

## v36
Install over v35, jangan uninstall (app0/save tetap). Perbaikan dari crash v35
(~16 menit, banyak ganti skala, bad_alloc): memori shader/pipeline-cache kini
terbatas (LRU + rotate cache >12 MiB) dengan log `gpu mem:` tiap menit; toggle
2x Penuh/Pintar di menu in-game kini benar-benar berlaku (nilai tersimpan
menang atas pilihan Setup, yang berlaku sebagai default launch pertama);
alpha-scissor di Penuh kembali perilaku sebelum v35; layar Asli tepat 16:9
di tengah (1920x1080, pillar 240/240 di layar 2400x1080; Hor+ tidak berubah).
File 20.723.747 byte, SHA-256
`8e6afd918dbbe183616b9c0bd43f05eaed13392f124447f598d2d138a3466d98`.
Drive: [REDACTED-DRIVE-LINK]
Uji: sesi >=20 menit dengan banyak ganti skala; title Penuh lalu toggle
Pintar di menu in-game (dan sebaliknya lewat Setup); screenshot pillar;
kirim session log + perf CSV. Belum terbukti beres sebelum uji HP ini.

## v37
Tata letak layar kembali seperti v20 (basis native 960:544, dw1905,9/dx247,1
di 2400x1080), mencabut centering 16:9 persis v36. Fix v36 lain (memori,
precedence Pintar, GPU, queue) dipertahankan; bug tekstur v20 tidak kembali.
versionCode 39, 1.00-importer37, SHA-256
`58d79d7b1ff682daabd42666ef9aedf2c410b382f8f68bcaa2c1aef013b0219f`.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v36, jangan uninstall. Uji screenshot tata letak + log/perf.

## Update v38 — rasio layar
V37 masih squeeze 15/16: FXAA fused v25 menyampel seluruh tekstur pitch
1024 (2048 di 2x) termasuk padding, bukan picture 960 (1920). V38 meneruskan
lebar tekstur sumber dan memetakan uv hanya ke picture. Present rect v37
dx247,1/dw1905,9 dipertahankan; pillar diharapkan 247/247 seperti v20.
versionCode 40, 1.00-importer38, SHA-256
8d09a00ab840687e3b3e38814058bf7dcf3b92b79dba2a443b069db865dad237.
Install menimpa v37, jangan uninstall.

## Update v39 — delay, Macro, kustomisasi, touchscreen, toast kecil
Present hold maks 1 edge + press latch (tap pendek tidak hilang). Setting
kontrol: mode Emulator/Macro; Macro = L Shinobi, Lock-on, Limit Break,
R Block, NA1/NA2/NA3 (L+Square/Triangle/Circle bersamaan), Square besar,
Triangle/Circle/X, analog kiri, geser kamera. Semua tombol kedua mode bisa
di-drag (toggle Edit button positions), tersimpan per mode, reset per mode.
Sentuh area game = touchscreen Vita 1920x1088 (menu bisa dipencet; toggle
Vita touchscreen). Semua toast diperkecil. versionCode 41, SHA-256
a46980a9e2eabaf6366960b2e764cf8327efa34d97c1cbae0605362c31e532a9.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v38, jangan uninstall.

## Update v40 — flicker + RAM
Uji v39 (Emulator): flicker beberapa scene, stuck loading, RAM 89-91%
(RSS proses sampai 2,8 GB). Present hold 1 edge v39 dicabut (kembali hold 2
ala v38; press latch tetap) karena hold 1 + mailbox tersangka flicker.
Cache tekstur dibatasi 512 MB (was default 1024) + eviksi LRU sampai di
bawah budget; log `gpu mem:` kini memuat textures/targets/views/depths.
Fitur v39 lain dipertahankan. versionCode 42, SHA-256
03c389d34604b65eeb263b35f8b7ed39789cc3cf8fa9d57bc6889525d8ae8767.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v39, jangan uninstall.

## Update v41 — mode Mobile (gaya Wuthering Waves)
Mode kontrol ketiga Mobile selain Emulator/Macro: joystick transparan
melayang di titik sentuh kiri, geser kamera di area kanan bebas, Attack
besar agak tengah, Jump kanan tengah, Dash pojok kanan bawah, skill
melengkung Heavy/NA1/NA2/NA3/Shinobi, Lock-on kecil di atas cluster,
Block/Limit ikon kecil atas, D-pad kecil di atas joystick (toggle
Mobile D-pad, bisa disembunyikan/digeser; Lock-on/Limit terpisah).
Tap pendek tetap touchscreen Vita (menu bisa dipencet). Semua tombol
bisa digeser, tersimpan per mode. Fix v40 dipertahankan.
versionCode 43, SHA-256
16e5c707544f021f92b09a85f6bcd76f5bdcea59cc8e08c3bff829f74f1cc554.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v40, jangan uninstall.

## Update v42 — RAM, flicker/skill, Smart Enhance
Uji v41: flicker sedikit, RAM tinggi, frame drop terutama skill.
RAM: frame-history debug mati, ring buffer diperkecil
(32/4/8/16 MiB), halaman memblock bebas dikembalikan ke OS.
Flicker/skill: hasil CAS di-cache per frame, present ulang gambar
sama tidak lagi menjalankan CAS penuh. Smart Enhance di menu
Display: toggle, mode Standar/Vivid/Sinematik/Kustom, slider
Saturasi/Ketajaman/Kontras/Kecerahan, tersimpan, fuse ke pass
sharpening yang sudah ada (tanpa pass tambahan). Mode Mobile
v41 dipertahankan. versionCode 44, SHA-256
aca4d2434553637891ea91967b8a105ee7b2d271d14c170a8e52c40de7dc9ea6.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v41, jangan uninstall.

## Update v43 — judder + ukuran tombol per tombol
Goyang/judder v42 = re-present bebas selama jari menahan tombol
(window 35-50/s untuk game 30 fps). Sekarang re-present tanpa
frame baru dibatasi lagi; highlight update di frame berikutnya
dan langsung saat press/release. Pacing phase-locked.
Setting ukuran per tombol 0,5-2x (Controls > Touch, pemilih
< > + slider, tersimpan per mode, reset per mode).
versionCode 45, SHA-256
a860a80cfd724ac56e0d60ab9d8b5c0f75c031c915fb846e267bc99576ef3510.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v42, jangan uninstall.

## Update v44 — RAM, judder, tombol macro + label kustom
RAM naik terus di v43: guest malloc sekarang memakai ulang blok
yang sudah di-free (sebelumnya free tidak melakukan apa-apa,
jadi tiap malloc menumpuk selamanya). Log `gpu mem` kini juga
menampilkan heap_top + malloc live/free supaya sumber RAM
berikutnya kelihatan. Judder: press/release sentuh tidak lagi
memicu present ekstra di antara frame game.
Baru di Controls > Touch:
- **Custom macro buttons**: sampai 8 tombol ekstra per mode
  (Emulator/Macro/Mobile terpisah), tiap tombol menekan
  kombinasi tombol Vita sekaligus (toggle L/R/Square/Triangle/
  Circle/Cross/D-pad/Select/Start). Add macro / Remove slot,
  posisi digeser di Edit button positions, ukuran + label
  seperti tombol lain.
- **Button label**: ganti label tombol terpilih (pemilih < >),
  kosong = label bawaan, tersimpan per mode.
versionCode 46, SHA-256
0349805c8234266b57ff487f149a71242dd6e2b94e717ff817966d86cc79d436.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v43, jangan uninstall.

## Update v44 FINAL — FPS (supersede v44 di atas)
Pakai file ini, bukan link v44 sebelumnya. Optimasi FPS tanpa
memotong visual Maksimal/Penuh: konversi shader F16 per pasangan
lane + pack saturasi ringkas + FMA, SOP2 scalar tanpa division,
log vo/input/addcont dimatikan/di-cache (80% log sesi sebelumnya),
CAS tanpa division per piksel + blit cache hanya area gambar.
Semua fix v44 (RAM malloc reuse, judder, macro/label kustom)
tetap ada.
versionCode 46 (sama), SHA-256
255d60e229cf433f9adddf312accf73c18f57a72924ed7d0c9b5ac4d93c4fd90.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v44/v43, jangan uninstall.

## Update v45 — tampilan awal kartu menu
Menu awal kartu vertikal ala Storm 4 Evolution (PLAY/GRAPHICS/
PERFORMANCE/DISPLAY/CONTROLS/DRIVER/SYSTEM), tanpa Online/Mods/
100% Save; System = export log. Install menimpa v44, jangan uninstall.

## Update v46 — patch Bahasa Indonesia
Kartu LANGUAGE untuk toggle Bahasa Indonesia/English (menu, dialog
cerita, tutorial, subtitle cutscene, tulisan gambar kecuali Jepang/
hit combo). Apply/rollback dari launcher saat game tidak jalan,
terverifikasi hash; rollback kembali persis Inggris asli.
Download: [REDACTED-DRIVE-LINK]
Install menimpa v45, jangan uninstall. Belum diuji di HP.

## Update v47 — RAM, video launcher, setting sinkron
- RAM: objek kernel kini slab padat + daur ulang (penyebab RAM membesar v46); cek baris `gpu mem` objlive/objrecy di log sesi.
- Tampilan awal: background video loop (mute, pause saat game jalan) + kartu liquid glass.
- Setting dalam game (Display/Game/Controls/Performance/Help) bisa diatur dari kartu launcher dan tersinkron dua arah; berlaku mulai Main berikutnya. Preset pemaksa tetap menimpa key terkait (ditandai di UI).
- Install menimpa v46, jangan uninstall.

## Update v48 — tombol Language, ukuran HUD, update/DLC

- Dialog LANGUAGE kini dua tombol besar yang selalu terlihat:
  "Bahasa Indonesia — pasang patch" dan "English — file game asli"
  (yang aktif ditandai). Di v47 pilihannya tidak tampil.
- HUD performa: slider Panjang (horizontal) dan Lebar (vertikal)
  terpisah 50–200%, di menu Performance dalam game dan di launcher;
  tersimpan dan sinkron dua arah.
- SYSTEM > Import update / DLC: pilih PKG lalu work.bin pasangannya.
  DLC dipasang utuh dan dikenali game. Update/patch: eboot barunya
  tidak bisa jalan di port ini (kode hasil recompile eboot v1.00),
  jadi hanya file datanya yang dipasang sebagai lapisan eksperimental
  di atas game dasar; bisa dimatikan/dihapus di SYSTEM > Update / DLC
  terpasang, game dasar tidak diubah.

## Update v49 — RAM fiber, launcher Storm + logo, macro/bahasa UI, HUD/opacity

Install menimpa v48, **jangan uninstall** (game, save, dan setting tetap).

- **RAM**: fiber kini didaur ulang (sebelumnya struct fiber menumpuk
  selamanya); cache state GPU per draw mengurangi kerja CPU render.
  Cek RAM HUD + baris `gpu mem` (fibers/recycled) di log sesi.
- **Launcher**: fullscreen penuh, panel setting ala Storm yang bisa
  di-scroll dan tidak terpotong, judul kini logo Senran Kagura
  Estival Versus (transparan, proporsional).
- **Macro + bahasa UI launcher**: editor macro kustom kini juga ada
  di launcher; bahasa UI launcher bisa Indonesia/English (LANGUAGE),
  terpisah dari bahasa teks game.
- **Dalam game**: angka HUD rata kiri rapat ke label, opacity per
  tombol tersimpan per mode, baris setting tidak terpotong, bahasa
  menu in-game (menu_lang: otomatis/English/Deutsch/Indonesia).
- **Patch Bahasa Indonesia 0.2.1**: nama stat tetap Inggris
  (Attack/Defense/Mastery/Luck), dialog/menu tetap Indonesia.
  Kalau patch lama (0.2.0) terpasang, buka LANGUAGE lalu pilih lagi
  "Teks game: Bahasa Indonesia" (tombolnya bertuliskan "Perbarui
  patch") — patch lama dikembalikan otomatis lalu versi baru
  dipasang, terverifikasi hash. Tidak perlu import ulang PKG.

versionCode 51 / 1.00-importer49, 27.683.143 byte, SHA-256
`39e780b01f05b3191eab0937e459bbcce1154863e20fb6236482398cb1dbb8d7`.
Drive: [REDACTED-DRIVE-LINK]
Belum diuji di HP: sesi >=15 menit rute sama (RAM/FPS, musuh api),
launcher/logo/panel, macro + bahasa UI, opacity/HUD/menu_lang,
migrasi patch, lalu kirim session log + perf.

## Update v50 — fullscreen game + HUD transparan

Install menimpa v49, **jangan uninstall**.

- Activity game kini immersive edge-to-edge sendiri seperti launcher:
  bar sistem disembunyikan, area cutout dipakai, inset tidak lagi
  menggeser frame ke bawah. Bagian atas hitam dan HUD/toast terpotong
  saat buka game diperbaiki.
- Background hitam HUD FPS/performa dihilangkan (transparan);
  teks dan grafik diberi shadow gelap supaya tetap terbaca.

versionCode 52 / 1.00-importer50, 27.687.239 byte, SHA-256
`546cbcaad6fcd035af75d3d7f99aeb07d140e9d822555859e26ada16009fa31d`.
Drive: [REDACTED-DRIVE-LINK]
Belum diuji di HP: buka game, cek atas layar + HUD/toast utuh dan
HUD transparan terbaca; kirim screenshot/log bila masih bergeser.

## Update v51 — force-close stage + launcher + area camera

Fix jalur lost-wake kernel (assertion libult Waiter saat masuk stage),
scroll launcher natural, nomor kartu dihapus, warna launcher mengikuti
karakter video background, area camera bisa dikustomisasi posisi/ukuran/
opacity/label seperti tombol lain. Install menimpa v50, jangan uninstall.
versionCode 53 / 1.00-importer51, 27.687.239 byte, SHA-256
`1d68030b05054deec147915e889cc2ba1e3646fa91da309be12aec4906ede68d`.
Belum diuji di HP.

## Update v52 — bisect force-close (shell v51 + runtime v48)

V51 masih force close masuk Pantai Tropis (assertion libult Waiter yang
sama), v48 aman. V52 mempertahankan launcher/shell v51 (scroll natural,
warna karakter, tanpa nomor kartu, logo, fullscreen, patch ID 0.2.1)
tetapi runtime `libmain.so` dikembalikan persis v48. Sementara itu UI
in-game v49-v51 (HUD transparan, opacity per tombol, bahasa menu,
area camera kustom) kembali ke perilaku v48; setting tersimpan tidak
dihapus. Install menimpa v51, jangan uninstall.
versionCode 54 / 1.00-importer52, 27.670.855 byte, SHA-256
`f7b46e713ba9279cecb0723b2be8b13cbf9ba6793650a99f273ae7336b602830`.
Drive: [REDACTED-DRIVE-LINK]
Belum diuji di HP: masuk Pantai Tropis rute yang sama 2x; kirim session
log + perf bila masih force close.

## Update v53 — bisect force-close (UI + state cache, kernel v48)

V52 aman di HP: regresi ada di runtime v49-v51, bukan launcher.
V53 mengembalikan UI in-game v49-v51 (HUD transparan + angka rata
kiri, opacity per tombol, bahasa menu in-game, area camera kustom)
plus tepat satu tersangka: per-draw GPU state cache v49. Kernel
dikembalikan ke perilaku v48 (fiber recycling v49 dan fix lost-wake
v51 dicabut), jadi RAM fiber akan menanjak lagi seperti v48 selama
bisect ini. Install menimpa v52, jangan uninstall.
versionCode 55 / 1.00-importer53, 27.687.239 byte, SHA-256
`f4ad4f5f8207fa45d7a49b2c8340d77bfee669553fb305bab9e2aa42e253ddf7`.
Drive: [REDACTED-DRIVE-LINK]
Belum diuji di HP: masuk Pantai Tropis rute yang sama 2x Penuh +
cek UI di atas; kirim session log + perf. Aman berarti tersangka
kernel v49/v51; force close berarti state cache (atau UI).

## Update v54 — FPS drop v53, diet overlay/window

V53 bisa masuk game tetapi FPS combat drop vs v52 (perf: frame
61 vs 34 ms pada draws/render yang sama; lewat ambang vblank).
V54 memangkas biaya overlay per present: shadow teks HUD 5x -> 1x,
opacity per tombol dan posisi/ukuran/label/macro tombol di-cache
(tidak lagi lookup settings tiap present). Kernel tetap perilaku
v48 dan state cache dipertahankan, jadi tersangka crash v49/v51
tetap mati. Install menimpa v53, jangan uninstall.
versionCode 56 / 1.00-importer54, 27.687.239 byte, SHA-256
`bbc338658e3f7a6d0debdfd8f449266a95d26b7dd914a044f32b339919dab4e9`.
Drive: [REDACTED-DRIVE-LINK]
Belum diuji di HP: combat rute yang sama 2x Penuh, banding FPS
vs v52/v53, cek HUD/opacity/camera/drag tombol; kirim session
log + perf.

## Update v55 — bisect FPS, state cache dicabut
V54 FPS tidak membaik (median combat 19,2 vs v52 29,1, GPU tidak
jenuh, frame guest terlambat). V55 mencabut per-draw state cache
v49 saja; UI v49-v51 + diet overlay v54 + kernel v48 dipertahankan.
APK `senran-kagura-estival-versus-pcse00787-importer55.apk`,
27.687.239 byte, versionCode 57, SHA-256
`d19d406768d8773e013bbd808c6e8eae2aba227157c449f6bdac0f12b735fa84`.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v54, jangan uninstall. Belum diuji di HP: combat
rute yang sama 2x Penuh, banding FPS vs v52/v54; kirim session
log + perf.

## Update v56 — bisect UI, HUD v48 sementara
V55 masih frame drop (median combat 20,9 vs v52 29,1; screenshot
CPU 25% GPU 43% FPS 18, GPU tidak jenuh), jadi state cache bukan
penyebabnya. V56 mengembalikan HUD ke panel hitam v48 tanpa shadow
sementara; opacity per tombol, area camera, menu_lang, kernel v48,
dan state-cache-off dipertahankan.
APK `senran-kagura-estival-versus-pcse00787-importer56.apk`,
27.687.239 byte, versionCode 58, SHA-256
`d07c50591621bd243710918269d759cd4d6874fc5892626cad2cb68965102759`.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v55, jangan uninstall. Belum diuji di HP: combat
rute yang sama 2x Penuh, banding FPS vs v52/v55; kirim session
log + perf.

## Update v57 — bisect UI, opacity/camera/menu_lang dicabut
V56 tetap lag (median combat 21,3 vs v52 29,1), jadi HUD bukan
penyebabnya. V57 mencabut sementara opacity per tombol, area
camera kustom (swipe jari bebas = kamera lagi), dan menu_lang
Indonesia; HUD v48, kernel v48, state-cache-off dipertahankan,
setting tersimpan tidak dihapus.
APK `senran-kagura-estival-versus-pcse00787-importer57.apk`,
27.683.143 byte, versionCode 59, SHA-256
`fe746eb09882836fb6cacfb863fc8637f1d36480e8d8d142d87dfb0fe9e6093f`.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v56, jangan uninstall. Belum diuji di HP: combat
rute yang sama 2x Penuh, banding FPS vs v52/v56; kirim session
log + perf.

## Update v58 — konfirmasi persis UI/runtime v48
V57 masih frame drop belasan FPS (median combat 21,0 vs v52 29,1,
GPU tidak jenuh), jadi opacity/camera/menu_lang bukan penyebabnya.
Audit: APK v52 vs v57 hanya beda manifest/libmain/signature, delta
tersisa seluruhnya di libmain rebuild. V58 memakai libmain persis
v48 (sama seperti v52 yang aman/29,1 FPS) di atas shell sekarang;
UI in-game v49-v51 sementara kembali perilaku v48, setting
tersimpan tidak dihapus.
APK `senran-kagura-estival-versus-pcse00787-importer58.apk`,
27.670.855 byte, versionCode 60, SHA-256
`fd7c1e3ba7dad85352ef529ba6994ffd54c7b1bad487cf4d0bd5e47dcd2a42c6`.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v57, jangan uninstall. Belum diuji di HP: combat
rute yang sama 2x Penuh, banding FPS vs v52/v57; kirim session
log + perf.

## Update v59 — HUD transparan murah di atas v58
V58 FPS enak lagi (median combat 27,6, drop 20-30), jadi penyebab
regresi terkonfirmasi di libmain rebuild. Audit: toolchain sama,
delta fungsi panas kecil; sisa tersangka revert manual kernel/gfx +
sisa UI v49-v54, belum terbukti satu pun. V59 mengembalikan SATU
fitur saja tanpa rebuild: HUD transparan murah (alpha panel/chip
HUD 0, teks/graph persis v48 tanpa shadow) via patch biner 6 byte
libmain v48. Fitur lain (opacity/camera/menu_lang) tetap belum
kembali, setting tersimpan tidak dihapus. Drop partikel api/burn
(draws>700: 23,9 FPS, render CPU 31,6 ms) belum diserang di v59
karena butuh perubahan gfx rebuild; dicatat sebagai kandidat
berikutnya supaya v59 tanpa regresi.
APK `senran-kagura-estival-versus-pcse00787-importer59.apk`,
27.670.855 byte, versionCode 61, SHA-256
`90205f8e0cfabe0ac00a9cbc463f2c10365ed1f1c3e614316e3564b4f1d43fa5`.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v58, jangan uninstall. Belum diuji di HP: combat
rute yang sama 2x Penuh + musuh burn/api, cek HUD terbaca, banding
FPS vs v58; kirim session log + perf.

## Update v60 — outline HUD hilang, angka mentok kiri
Patch biner libmain v59 (8 instruksi, tanpa rebuild): outline kotak
HUD normal dihapus (outline kuning edit posisi tetap), angka HUD
vertikal nempel di kanan labelnya, ekor ms/game mengikuti nilai.
APK 27.670.855 byte, SHA-256
`7312510bc91fe784da42a72fee3dc7dd4d2e1c25b4781d77c5ca1fe076c3f868`.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v59, jangan uninstall. Belum diuji di HP.

## Update v61 — early partial flush untuk drop burn/api
Satu perubahan gfx tanpa rebuild dan tanpa potong visual: launch env
RECOMP_EARLY_FLUSH_DRAWS=384 (scene besar disubmit sebagian lebih awal
supaya GPU jalan selagi CPU mencatat sisanya; libmain persis v60).
APK 27.670.855 byte, SHA-256
`e6a62758ab2d5a0bf4ab48d89cfeb45bd9e0c7bfc8b7808156670a977acfb2df`.
Drive: [REDACTED-DRIVE-LINK]
Install menimpa v60, jangan uninstall. Belum diuji di HP; tes combat
musuh burn/api, cek FPS drop + judder/flicker, kirim log + perf.

## Update v62 — CAS langsung (POST_CACHE=0), early flush dicabut
- V61 aman tanpa freeze tapi drop burn/api tidak membaik (draws>700 fps 22,6 vs v58 23,9), jadi early flush 384 dicabut kembali 0.
- Satu perubahan baru: `RECOMP_POST_CACHE=0` — CAS + Smart Enhance langsung ke swapchain tanpa blit full-screen ekstra tiap frame baru; piksel/visual identik, libmain sama persis v60, tanpa rebuild.
- APK: `senran-kagura-estival-versus-pcse00787-importer62.apk`, versionCode 64, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v61, jangan uninstall. Belum diuji HP; tes combat burn/api rute sama + log/perf.

## Update v63 — GPU async workers 3->5
- V62 terbukti membantu bin tengah (draws>50 fps median 29,4 vs v58/v61 27,6; window/post 8,6-9,1 -> 6,2 ms/mark), tapi bin burn terberat draws>700 masih ~23,0 fps.
- Satu perubahan: `RECOMP_GPU_ASYNC_THREADS=5` (worker build shader/pipeline; default upstream 2/3 dari 8 core). Visual sama, POST_CACHE=0 dipertahankan, libmain sama persis v60, tanpa rebuild.
- APK: `senran-kagura-estival-versus-pcse00787-importer63.apk`, versionCode 65, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v62, jangan uninstall. Belum diuji HP; tes combat burn/api rute sama + log/perf.

## Update v64 — GPU async workers 3->2 (v63 gugur)
- Tes HP v63: lebih parah + nyendat (draws>50 fps median 27,1 vs v62 29,4; low1 17,2 vs 20,6). Async 5 gugur, jangan dinaikkan lagi.
- Satu variabel vs v62: `RECOMP_GPU_ASYNC_THREADS=2`. Visual sama, POST_CACHE=0 dipertahankan, libmain sama persis v60, tanpa rebuild.
- APK: `senran-kagura-estival-versus-pcse00787-importer64.apk`, versionCode 66, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v63, jangan uninstall. Belum diuji HP; tes combat burn/api rute sama + log/perf.

## Update v65 — fence stats 0 di basis v62 (async 2 gugur)
- Tes HP v64: draws>700 fps median 21,8 vs v62 23,0 (draws sebanding 939 vs 924); async 2 gugur, kembali 3.
- Satu variabel vs v62: `RECOMP_GPU_FENCE_STATS=0`. Visual game sama; baris GPU HUD bisa fallback/- sementara. Fetch hanya ~1,6/frame, jadi fetch threads dilewati. Libmain sama persis v60, tanpa rebuild.
- APK: `senran-kagura-estival-versus-pcse00787-importer65.apk`, versionCode 67, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v64, jangan uninstall. Belum diuji HP; tes combat burn/api rute sama + log/perf.

## Update v66 — build kontrol rebuild (env persis v62)
- Tes HP v65: median FPS setara v62 (29,4), low1 lebih buruk (19,1 vs 20,6), nyendat sedikit; bin burn lebih ringan bebannya jadi tidak sebanding. Fence stats 0 tidak terbukti untung, kembali 1 (GPU HUD kembali). Koreksi: drop burn tergantung karakter (baju biru berat, lain mendingan) — tes wajib karakter sama.
- Satu variabel vs v62: libmain hasil rebuild source sekarang (tanpa perubahan perilaku baru) menggantikan patch biner v60; env sama persis v62. Ini build kontrol untuk membuktikan rebuild netral sebelum optimasi recording/zero-copy.
- APK: `senran-kagura-estival-versus-pcse00787-importer66.apk`, versionCode 68, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v65, jangan uninstall. Belum diuji HP; tes Pantai Tropis + combat burn karakter sama + log/perf. Fallback v62/v65 bila FPS jatuh.

## Update v67 — akar regresi rebuild: fiber_unregister v48 dipulihkan
- Tes HP v66: lebih parah + nyendat (draws>50 fps 22,2 vs v62/v65 29,4; render/pass CPU sama, frame terlambat kuantisasi vblank). Build kontrol rebuild gagal setara v62.
- Akar: revert manual kernel v53 menghapus `fiber_unregister` strand-exit v48, jadi daftar/hash fiber membengkak selamanya (log v66 fiblive == fibers dibuat, 185 ribu di frame 2710) dan operasi fiber di bawah flock makin mahal sepanjang sesi. V67 memulihkan unregister persis di 5 jalur keluar strand mati v48; recycling/lost-wake/state cache/opacity/camera/menu_lang tetap mati, env persis v62/v66.
- APK: `senran-kagura-estival-versus-pcse00787-importer67.apk`, versionCode 69, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v66, jangan uninstall. Belum diuji HP; tes Pantai Tropis + combat burn karakter baju biru 2x Penuh + log/perf, cek fiblive jauh di bawah fibers. Fallback v62/v65 bila FPS masih jatuh.

## Update v68 — instrumentasi recording draw
- Tes HP v67: peningkatan dikit + nyendat; fps median 29,7, burn draws>700 25,6, fiblive 5-7 (akar regresi rebuild sembuh). V68 hanya menambah diagnostik RECOMP_RECORD_STATS=1 (pecah biaya recording draw, baris "gpu record:" 1/dtk), visual sama.
- APK: `senran-kagura-estival-versus-pcse00787-importer68.apk`, versionCode 70, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v67, jangan uninstall. Belum diuji HP; tes combat burn karakter baju biru 2x Penuh + log/perf.

## Update v69 — prefilter bounds alpha-scissor di Penuh
- Tes HP v68: burn draws>700 fps 25,2, record 18,19 ms dengan bounds 16,77 ms (uniform 0,92, issue 2,32); fence busy 59% wall, jadi nyendat scene terutama CPU bounds, bukan GPU jenuh. Di Penuh bounds hanya berguna untuk kandidat alpha-scissor ketat, tapi dihitung untuk semua draw blended termasuk partikel burn.
- V69 menerapkan gate kandidat/scissor murah sebelum bounds; Pintar/overdraw jalur lama persis, visual sama, RECORD_STATS tetap menyala untuk verifikasi.
- APK: `senran-kagura-estival-versus-pcse00787-importer69.apk`, versionCode 71, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v68, jangan uninstall. Belum diuji HP; tes burn karakter baju biru 2x Penuh + log/perf, cek bounds runtuh dan tidak ada teks/HUD terpotong. Fallback v67/v68.

## Update v70 — early flush 256 sesudah bounds runtuh
- Tes HP v69: bounds 16,77->0,09 ms, record 18,19->1,72 ms, pass 19,59->4,06 ms, render 32,8->15,9 ms di draws>700, tapi fps burn 24,8 belum naik. Bottleneck pindah ke first-submit lag 14,3 ms + GPU busy 24,3 ms yang berjalan serial. Efek lain selain burn juga bisa drop menurut Nelliel.
- V70 satu variabel: early flush per 256 draw supaya GPU mulai lebih awal selagi CPU mencatat sisa; libmain persis v69, visual sama, RECORD_STATS tetap menyala.
- APK: `senran-kagura-estival-versus-pcse00787-importer70.apk`, versionCode 72, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v69, jangan uninstall. Belum diuji HP; tes burn karakter baju biru dan efek lain 2x Penuh + log/perf. Fallback v67/v69.

## Update v71 — early flush 256 gugur, RECORD_STATS mati
- Tes HP v70: masih nyendat. Bin >700 fps 26,4 pada draws lebih ringan (768 vs v69 837), low1 turun 22,9->20,5; fence detik berat scene GPU 21,9 vs 18,5 ms dan lag tidak turun -- split tile early flush lebih mahal dari overlap-nya. Early flush kembali 0 (basis v69).
- V71 satu variabel vs v69: diagnostik RECOMP_RECORD_STATS dimatikan; libmain persis v69, visual sama.
- APK: `senran-kagura-estival-versus-pcse00787-importer71.apk`, versionCode 73, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v70, jangan uninstall. Belum diuji HP; tes burn baju biru + efek lain 2x Penuh + log/perf. Fallback v67/v69.

## Update v72 — update besar CPU per-draw + fuse CAS/overlay
- Tes HP v71: draws>700 fps 25,0 (draws 900), low1 20,7; render CPU 16,2 ms tersebar pass/vfetch/shader/setup/bind/vbuf; detik berat GPU busy 23,6 ms (scene 17,7 + window 5,5), lag 15,0 ms, GPU 57% wall. Bukan shader compile/upload tekstur.
- V72: RECOMP_CPU_LEAN=15 (depthf field, setup lean, issue compare ekor-dulu + partial bind, hud guard) dan RECOMP_OVERLAY_FUSE=1 (HUD/tombol/menu digambar di pass CAS yang sama, bukan pass swapchain kedua). Visual/setting sama; RAM fiber dan overlap throttle sengaja tidak disentuh (tersangka crash/race, kandidat terpisah). Early flush tetap 0.
- APK: `senran-kagura-estival-versus-pcse00787-importer72.apk`, versionCode 74, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v71, jangan uninstall. Belum diuji HP; tes Pantai Tropis + burn baju biru + efek lain 2x Penuh + log/perf, cek HUD/tombol/menu utuh. Fallback v67/v69/v71.

## Update v73 — overlap throttle + RAM fiber restart + framegen 2x/HUD output
- Tes v72: 2x masih sering drop, 1,5x lancar, 1,5x framegen ~58 fps tapi HUD hanya base; RAM RSS 1,83 GB fibers 964 ribu.
- V73: soft throttle tunggu fence di luar gfx_lock (RECOMP_OVERLAP_THROTTLE=1); context-less fiber parked restart in-place + Cpu keluar struct (RECOMP_FIBER_RESTART=1, RAM tidak naik terus); framegen bisa di 2x mengikuti setting (preset tidak memaksa mati, default mati, gate base 25-40 ms tetap); HUD FPS output/base saat framegen jalan. Visual sama.
- APK: `senran-kagura-estival-versus-pcse00787-importer73.apk`, versionCode 75, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v72, jangan uninstall. Belum diuji HP; tes Pantai Tropis burn baju biru + efek lain 2x Penuh framegen off lalu on, sesi panjang cek RAM, kirim log+perf. Fallback v72/v71/v67.

## Update v74 — fix crash v73 saat MAIN
- V73 crash deterministik saat tap MAIN: assert libult WorkerThread.cpp:109, sceFiberSwitch ret 0x80590006 (E_FIBER_STATE) frame 3-5. Penyebab fiber restart identity reuse lintas guest Thread + TLS 0x43 basi.
- V74: restart in-place hanya same guest Thread (lintas thread clone+kill v72, hemat RAM combat tetap), reset state per-incarnation sebelum longjmp, ring fence guard RING_FENCES. Overlap/framegen 2x/HUD output-base dipertahankan, visual sama.
- APK: `senran-kagura-estival-versus-pcse00787-importer74.apk`, versionCode 76, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v73, jangan uninstall. Belum diuji HP; tes tap MAIN masuk title, lalu burn 2x framegen off/on + sesi panjang RAM, kirim log+perf. Fallback v72/v71/v67.

## Update v75 — RAM plateau: strand pool + struct Fiber separuh + idle release + purge
- Tes HP v74: frame drop minim membaik (2x Penuh draws>700 fps 29,60 vs v72 25,4; framegen 2x output 60,4 base 29,9; tanpa crash), tapi RAM masih naik 121,7 MB/menit (RSS 1045,8->1402,8 MB). fibers 320 ribu tapi fiblive hanya 3-32: proses lama TIDAK jalan terus; fibers adalah hitungan kumulatif inkarnasi yang pernah dibuat, fibslabs adalah struct mati yang tertahan tidak dipakai ulang. Render/overlap/framegen tidak disentuh.
- V75: (1) wait_cv+CbSleeper per strand dipool saat thread exit (RECOMP_STRAND_POOL=1); (2) struct Fiber 192->96 byte (flag uint8, nama interned cap 512, cond dipool saat unregister — bukan recycling struct, identitas dan 5 unregister v67 utuh, cross-thread restart tetap dilarang); (3) aux target + view idle >600 frame dilepas dan dibuat ulang saat perlu, colour/own_depth di 2400 frame sesudah download ke guest (RECOMP_TARGET_AUX_IDLE_FRAMES=600); (4) purge heap tiap menit (mallopt M_PURGE, RECOMP_MEM_TRIM=1); (5) baris gpu mem kini memuat fibpath restart,clone_cross,clone_unparked,init,attach + auxfreed + trim untuk membuktikan jalur churn dan slope RSS. Visual sama, budget texture tidak diturunkan.
- Jujur soal plateau: pool/cache/idle-release bounded dan level RSS harus turun dari v74, tapi slab Fiber masih linear ~96 byte/inkarnasi (~10,5 MB/menit pada churn v74) karena struct tidak boleh dipakai ulang (tersangka force-close v49). Plateau penuh belum dijanjikan sebelum tes HP; fibpath menentukan langkah berikutnya.
- APK: `senran-kagura-estival-versus-pcse00787-importer75.apk`, versionCode 77, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v74, jangan uninstall. Belum diuji HP; tes sesi panjang 5-10 menit combat 2x Penuh framegen off/on + log/perf, cek RSS slope/level, fibpath, views turun sesudah idle, fps bin >700 vs 29,60, visual sesudah idle. Fallback v74/v72/v71/v67.

## Update v76 — RAM konstan (fiber init reuse) + 21:9 Hor+ true POV
- Tes HP v75: FPS enak, RAM slope membaik (~13,4 MB/mnt akhir vs 121,7 v74) tapi belum konstan dan level 1,4 GB; fibpath membuktikan churn dari sceFiberInitialize per job (init 368.392, fiblive hanya 3).
- V76: fiber yang finalize saat parked/never-started disimpan dan dihidupkan lagi oleh init berikutnya di alamat yang sama (RECOMP_FIBER_INIT_REUSE=1, cap 64; bukan recycling umum), idle view/aux 600->180 frame + depth preload scratch dilepas, budget texture 512->320. Hor+ gepeng diperbaiki: ukuran window di-seed sebelum game mulai supaya hook kamera melihat k melebar sejak awal, plus opsi eksplisit "21:9 Hor+" di Pengaturan Layar (POV melebar tanpa stretch, bar tipis atas-bawah di layar 20:9). Default tetap Asli 16:9.
- APK: `senran-kagura-estival-versus-pcse00787-importer76.apk`, versionCode 78, Drive komz [REDACTED-DRIVE-LINK] Install menimpa v75, jangan uninstall. Belum diuji HP; tes MAIN, Pantai Tropis burn 2x Penuh framegen off/on 5-10 menit + 21:9 Hor+, kirim log/perf, cek RSS landai, fibpath reuse, POV tidak gepeng. Fallback v75/v74/v72/v71/v67.

### v77
RAM fiber contextful reuse + Hor+ applied-k (present mengikuti kamera, anti-stretch). Install menimpa v76, jangan uninstall. Drive: [REDACTED-DRIVE-LINK]

### v78
Hor+ hanya gameplay 3D: cutscene/movie rasio asli, 2D besar title/menu native, HUD frame stabil (HP/dialogue), bounds HUD prefilter+cache untuk frame drop/judder Hor, Fullscreen Hor+ 20:9 penuh/21:9/Asli sync launcher-in-game. Install menimpa v77, jangan uninstall. Drive: [REDACTED-DRIVE-LINK]

### v79
Semua kena Hor+ kecuali UI HP + UI kompas (native stabil di gameplay), title seperti v78, cutscene 16:9 stabil (hysteresis, tidak toggle per frame). Menu/dialogue/loading/scene lain Hor+ wide. RAM reuse v78 dipertahankan (terbukti reuse 99,98%, RSS plateau ~1,28 GB). Install menimpa v78, jangan uninstall. Drive: [REDACTED-DRIVE-LINK]

### v80
Semuanya Hor+ tanpa terkecuali (title/menu/dialogue/loading/HP/kompas wide), movie/cutscene tetap 16:9 FIT stabil (fix underflow age penyebab flicker v79, present per frame slot, framegen tidak blend lintas transisi). UI setting in-game + tulisan launcher dirapikan ID/EN (subjudul, help tiap row, panel lebih tinggi, scroll per-tab, footer Android tanpa F12), Bahasa Indonesia menu aktif lagi (rollback menu_lang=en bila perlu), SYSTEM paling bawah Kredit: Artoria Pendragon. Install menimpa v79, jangan uninstall. Drive: [REDACTED-DRIVE-LINK] — belum diuji HP; tes Fullscreen+21:9 boot/movie/title/menu/dialogue/loading/gameplay/cutscene + setting tiap tab, kirim log+perf (transisi aspect target 2/cutscene). Fallback v79.

### v81 — preset Lowest (Helio G80/RAM 4 GB), HUD opacity, UI setting modern
- Pilih **Lowest** di launcher > Preset (atau Reset ke Lowest di setting Display/Performance). Default ditulis sekali: render 1x Penuh, layer efek 0,5x, present ringan (lewati CAS/Smart Enhance/sharpen) + FXAA Cepat aktif, Smart Enhance mati, penajaman 0, filter tekstur 1x, shadow Asli Vita, framegen mati, Asli 16:9, cache tekstur 224 MB, thread Helio G80. Sesudah itu tiap item bisa diubah satu-satu di launcher (Display/Game/Controls/Performance/Help) dan dalam game (Display/Performance); pilihan individual persisten dan tidak ditimpa saat Main. Reset/reselect menerapkan ulang default dan menimpa pilihan individual terkait Lowest.
- Pintar di render 1x hampir tidak ngaruh karena layer efeknya tetap 1x. Lowest menurunkan layer efek transparan besar/2D ke 0,5x; partikel skill depth-tested tetap di scene. Render utama dinamis/0,75x tidak dibuat (tidak aman di arsitektur skala saat ini); gambar utama tetap 960x544, efek/2D lebih lembut.
- HUD: launcher Performance / dalam game Performance > Tampilan HUD — opacity teks/grafik (20-100%), background hitam nyala/mati (panel ringkas pas isi, default mati/transparan), opacity background (0-100%, terpisah). Preview live dalam game; tombol sentuh tidak terpengaruh. Preset Lowest tidak mengubah HUD ini.
- UI setting launcher + dalam game diperbarui modern (kaca gradien, kartu grup, pill aksen, chip waktu berlaku, label manusiawi tanpa 0/1 mentah) di semua kategori; setting/key/default lama dipertahankan.
- APK: `senran-kagura-estival-versus-pcse00787-importer81.apk`, versionCode 83. Drive komz: [REDACTED-DRIVE-LINK] (size+MD5+parent terverifikasi cocok lokal). Install menimpa v80, jangan uninstall. Belum diuji HP; tes G80 rute combat sama, cek log `post v81: aa 2 lean 1` + fxaa naik/cas diam + `effect-layer 480x272`, kirim log+perf. Fallback v80.

### v82 — Native 60 asli (eksperimental), framegen eksklusif, wording Lowest generik
- Setting **Frame rate / Native 60** di launcher dan dalam game (Game): **30** = asli stabil (default, tidak berubah). **Native 60** membuka pacing guest sendiri ke target 60 (swap-interval hook di begin-frame; delta game elapsed-time ~1,0/frame), jadi guest update/render sampai 60 frame unik/detik — bukan framegen blend, bukan present duplikat. Framegen otomatis mati dan saling eksklusif. Movie/video mundur ke 30 (fallback, HUD `N*`); dialog/cutscene in-engine tetap Native 60 eksperimental. Rekomendasi render **1x lalu 1,5x**; 2x mungkin tidak kuat, terutama combat banyak efek. Cek kecepatan animasi/timer/combo/audio dibanding mode 30 — belum teruji HP, kecepatan benar tidak diklaim.
- HUD Native 60 menunjukkan `N` (frame guest unik) + dt; framegen menunjukkan `FG` output/base. Log `native60:` per detik + kolom perf CSV baru membuktikan guest_unique/dt/edges/input/fallback.
- Preset **Lowest** tetap sama fungsi/settingnya, teksnya sekarang generik (`paling ringan`, opsi thread `2 inti besar`) tanpa menyebut perangkat/RAM tertentu. Maksimal tetap tanpa pangkas dan tidak menimpa frame rate; Lowest tidak mengubah Native 60.
- APK: `senran-kagura-estival-versus-pcse00787-importer82.apk`, versionCode 84. Drive komz: [REDACTED-DRIVE-LINK] (size+MD5+parent terverifikasi cocok lokal). Install menimpa v81, jangan uninstall. Belum diuji HP; tes 1x lalu 1,5x di scene ringan/dialog/combat/skill/cutscene, kirim HUD/log/perf. Fallback v81.

### v83 — efisiensi Native 60 2x, sensitivitas kamera, counter flicker/RAM
- Shader efek lebih pendek: VPCK F16->U8 normalized memakai PackUnorm4x8 (7 op dari ~47) untuk kasus ketat; kill-switch `RECOMP_VPCK_F16U8_PACK=0`. CPU per-draw: cache lookup getenv/settings + hash shadow (`RECOMP_CPU_LEAN2=1`, `=0` perilaku v82). Visual/Maksimal tidak dipangkas; ms hemat belum terukur HP, 60 stabil 2x tidak diklaim.
- Counter baru: `window: present seq/dropped/repeat` (bukti flicker/drop mailbox), `gpu mem2` (PSS/private/shared + rings/batch + merge-cand draw berurutan state sama) untuk atribusi RAM ~1,66 GB dan bukti sebelum draw merging. Mailbox+2 tetap; flicker tidak diklaim beres.
- **Sensitivitas kamera** 25-300% (default 100% = lama persis) di launcher Controls + in-game Controls: hanya geser kamera mode Macro/Mobile; tidak mengubah analog kanan fisik/Emulator, mouse, gyro, tap Vita, tombol, atau makro.
- APK: `senran-kagura-estival-versus-pcse00787-importer83.apk`, versionCode 85, 27.720.007 byte, SHA-256 35a3a22f9c3ac512045777904019241de9cc2486aa884eb64fd93349bf38a498, MD5 f010ddd178effed1e4e473c36135f148. Drive komz/APK: [REDACTED-DRIVE-LINK] (parent+size+MD5 terverifikasi). Install menimpa v82, jangan uninstall. Tes render tetap 2x rute/setting sama v82 + skill ramai + kedip + kamera 50/100/200%, kirim HUD/log/perf. Fallback v82.

### v84 — pacing anti-flicker, post cepat opsional, deadzone 0-50%, kredit tautan
- Koreksi: log tes "v83" ternyata menjalankan libmain v82 (tanpa counter v83), jadi VPCK/LEAN2 v83 belum teruji HP. V84 menambah build stamp di baris pertama session.log (`build: importer84 vc86 ...`) supaya log selalu jelas binernya; sesudah install, force-stop app sekali.
- **Pacing present anti-flicker** (Display, default nyala): mencegah mailbox membuang frame saat GPU 95-100% (flicker). Frame terbaru tetap tampil; matikan hanya untuk membandingkan. **Post cepat** (Display, default mati): CAS/Smart Enhance di resolusi render lalu upscale, GPU lebih ringan, gambar sedikit lebih lembut; Maksimal tetap kualitas penuh. A/B keduanya di scene sama.
- Counter baru: present fast-submits/min-interval, `anim-cadence` (begin-frame/s + delta60; bukti gerakan Native 60), gpu mem2 sejak ~5 detik, merge-cand tanpa biaya memcmp ulang.
- **Deadzone analog kiri/kanan** 0-50% (default 0% = lama) di launcher + in-game Controls: radial, controller fisik + analog sentuh, defleksi penuh tetap maksimum. Tidak mengubah geser kamera/tombol/makro.
- Ikon tombol sentuh baru (vektor orisinal): Attack katana, Heavy pedang silang, Dash panah kecepatan, Jump chevron, Shinobi shuriken, Block perisai, Lock-on crosshair, NA spark, Limit burst; label kata tetap kecil di bawah ikon (Mobile/Macro), bentuk Vita kecil di Emulator, label custom tetap teks.
- SYSTEM: "Referensi build: nativ-SP" (GitHub Luufen/nativ-SP) dan "Background: Senran Kagura - Miyabi — Hyper///Soby" (Steam) bisa diketuk; kredit Artoria Pendragon tetap paling bawah. Tombol sama di Help dalam game.
- APK: `senran-kagura-estival-versus-pcse00787-importer84.apk`, versionCode 86, 27.728.199 byte, SHA-256 004ef7d1866e4ac6d28b43d5b276b960be6f1c93978c88e2ce3fc3aae7b095e1, MD5 74acd5214420ad816481d9297b8c1b56. Drive komz/APK: [REDACTED-DRIVE-LINK] (parent+size+MD5 terverifikasi; upload v84 pertama superseded, jangan pakai). Install menimpa v83, jangan uninstall. Tes render tetap 2x rute sama + skill GPU 95-100% + gerakan Native 60 vs 30 + A/B Post cepat + deadzone drift kecil vs defleksi penuh, kirim HUD/log/perf. Fallback v83.

### v85 — ikon tombol gaya referensi
- Hanya ikon tombol sentuh yang berubah: lingkaran gelap translusen, glyph putih tebal orisinal, tanpa label kata untuk aksi inti Mobile/Macro. Attack katana besar, Heavy/NA1 snowflake-spark, NA2 spark, NA3/Limit burst, Dash figur berlari, Jump figur melompat, Shinobi shuriken, Block perisai, Lock-on target; NA hanya numeral kecil. Emulator tetap bentuk Vita kecil, label custom tetap teks, drag/resize/opacity/pressed/hit area sama.
- APK: `senran-kagura-estival-versus-pcse00787-importer85.apk`, versionCode 87, 27.728.199 byte, SHA-256 0fee48451a1f505bed0f2476f90cd818ab96e8ebca6f0604766f7ca87dee0d6b, MD5 365d561ab1e64dd484ed4997c8538694. Drive komz/APK: [REDACTED-DRIVE-LINK] (parent+size+MD5 terverifikasi). Install menimpa v84, jangan uninstall; sesudah install force-stop app sekali. Fallback v84.

### v86 — ikon hitam di lingkaran terang + Aerial (DRAFT, belum build/upload)
- Ikon tombol sentuh mengikuti referensi Nelliel: ikon hitam detail (katana, katana silang, shuriken 3/4/8 bilah dari sheet referensi) di lingkaran putih/terang dengan label di bawah ikon. Attack katana panjang, Heavy katana yang sama jauh lebih pendek, Skill 1/Skill 2/Secret menggantikan label NA1/NA2/NA3 di Mobile/Macro. Tombol baru **Aerial** (R+Circle bersamaan) di Mobile kiri Skill 2, di Macro di bawah Secret; bisa digeser/di-resize/opacity/label per mode seperti tombol lain. Emulator tetap bentuk Vita, label custom tetap teks, stick/D-pad/menu/custom macro tidak berubah. Opacity per tombol kembali ada slidernya di Controls.
- Status: source selesai + tes lokal (touch_controls 4564/0, objek android-arm64 overlay/window/ui_text compile), APK v86 (importer86, versionCode 88) BELUM dibuild/di-upload; belum ada link Drive. Fallback v85.
- Efisiensi v86 (source yang sama, belum build/upload): lima optimasi output-identik berkill-switch (semua default nyala, =0 jalur lama) -- tabel setup/key shader precompute di decode (`RECOMP_CPU_SETUP_MEMO`), tap tetangga FXAA texelFetch (`RECOMP_FXAA_TEXELFETCH`), CAS full-cover tanpa clear (`RECOMP_CAS_DONT_CARE`, pillar tetap di-clear), fetch copy full-rect tanpa load (`RECOMP_FETCH_DONT_CARE`), dan evict tekstur LRU sesudah upload sampai <=90% budget (`RECOMP_TEX_BUDGET_TRIM`). Estimasi: CPU ~1-3 ms, FXAA ~0,2-0,6 ms, clear/load ~0,1-0,6 ms, total GPU ~0,5-1,5 ms di scene berat -- target <16,7 ms/GPU <=91% di beban berat v84 (busy 18,65 ms) tidak dijamin tercapai tanpa tradeoff opsional (Pintar/post cepat); prioritasnya stabilitas/low1/dropped. Counter baris `gpu v86:` di log membuktikan tiap jalur kena atau tidak. Detail + verifikasi lokal di BUILD_LOG v86.
- v86 FINAL: Drive komz/APK [REDACTED-DRIVE-LINK] (27.781.447 byte, MD5 82bbe64bfe636e13e249f10a121882fb, parent/size/MD5 terverifikasi), versionCode 88. Install menimpa v85/v84, jangan uninstall, force-stop sekali. Belum diuji HP.

### v87 — ikon lingkaran abu-abu + Henshin + D-pad shuriken
- Ikon tombol Macro/Mobile dari sheet Nelliel: Attack katana tunggal, Heavy katana silang, Skill 1 shuriken 4-bilah, Skill 2 shuriken 8-bilah, Aerial dua karakter, Jump karakter+panah atas, Dash karakter+chevron, Secret gulungan terbuka, Henshin (dulu Shinobi) gulungan terikat; D-pad shuriken 4-bilah titik tengah. Layout/drag/resize/opacity/pressed/hit area/label custom/Emulator Vita dipertahankan; efisiensi v86 persis sama.
- APK: `senran-kagura-estival-versus-pcse00787-importer87.apk`, versionCode 89, 28.301.639 byte, SHA-256 8e6816a3852aada7d6985cf9f369327035635c6bbdf0ffb05419f81c0cc91a22, MD5 77d4602075f43cad9a52eca64991f484. Drive komz/APK: [REDACTED-DRIVE-LINK] (parent+size+MD5 terverifikasi). Install menimpa v86, jangan uninstall; sesudah install force-stop app sekali. Fallback v86. Belum diuji HP.

### v88 — CAS quad + opacity tombol + label Native 60
- CAS post-processing full-cover memakai quad tap-sharing (4 tap fetch + 5 quad swap, matematika/posisi tap sama; estimasi hemat GPU 0,4-0,7 ms belum terbukti), pillar/cache/Post cepat jalur lama, kill-switch RECOMP_CAS_QUAD=0, fallback otomatis CAS lama bila shader/quad tidak didukung. Counter log-only baru (fetch-copy/segmen/shadow/fb-blend) untuk kandidat optimasi berikutnya.
- Opacity tombol abu kini benar-benar mengikuti slider global/per-tombol (under-fill lama dihapus; Henshin Macro box+lingkaran memudar bersama; D-pad disamakan kekuatannya). Label launcher kanan atas + bawah MAIN mengikuti 30/Native 60/framegen tersimpan.
- APK: `senran-kagura-estival-versus-pcse00787-importer88.apk`, versionCode 90, 28.305.735 byte, SHA-256 242879a9007f176fa2f207917668b59ab60760252613d90beb8b0f6c0a36feec, MD5 8b7249c127ea619fa9dfcccba248db0d. Drive komz/APK: [REDACTED-DRIVE-LINK] (parent+size+MD5 terverifikasi). Install menimpa v87, jangan uninstall; sesudah install force-stop app sekali. Fallback v87. Belum diuji HP.

### v89 — CAS quad mati + shadow identity + opacity 5%
- Tes v88 membuktikan CAS quad meregresi window ~+1,0 ms vs v87, jadi v89 kembali CAS 9-tap (mediump k, amp hanya saat sharpen) + view shadow identitas tanpa div/mod per fragmen + opacity tombol global/per-tombol 5-100% (edit posisi minimal 35% visual).
- APK: `senran-kagura-estival-versus-pcse00787-importer89.apk`, versionCode 91, 28.309.831 byte, SHA-256 29391defbbf4f21b667cdd86a584e19d6ae6bd9dca38dbd6483454bd91c6a777, MD5 1886b1625f5869490056393f970fb74b. Drive komz/APK: [REDACTED-DRIVE-LINK] (parent+size+MD5 terverifikasi). Install menimpa v88, jangan uninstall; sesudah install force-stop app sekali. Fallback v87/v88. Belum diuji HP.

### v90 — Native 45 + framegen 30→45/60, 45→90, 60→120 + shadow tiled + counter pacing
- **Frame rate** sekarang **30 / Native 45 / Native 60** (launcher + dalam game). Native 45 eksperimental: guest dipacing host ke 45 frame unik/detik (grid 22,2 ms; di panel 60 Hz tampil pulldown 3:2). Native 60 seperti v82. Movie/video tetap mundur ke 30.
- **Frame generation** sekarang pilihan pengali: **Mati / 1,5× (30→45) / 2× (30→60, Native 45→90, Native 60→120 yang disubmit)**. Panel membatasi yang ditampilkan — 90/120 di panel 60 Hz tetap tampil maksimal 60, tapi ritme submitnya lebih rapat. Framegen menambah latency/ghosting dan berhenti saat movie. Kombinasi tidak valid (mis. Native 45 + 1,5×) tidak aktif dan dilabeli; setting lama framegen nyala terbaca 2× di base 30.
- Shadow identity sekarang menerima pasangan tiled (yang sebelumnya selalu ditolak: ident 0), counter pacing/flicker baru di log (`pacing v90:`) + kolom perf CSV baru, margin pacing bisa A/B via env. Visual/Maksimal/opacity 5% tidak berubah; CAS quad tetap mati.
- APK: `senran-kagura-estival-versus-pcse00787-importer90.apk`, versionCode 92, 28.313.927 byte, SHA-256 d0ca541f766d1803867cf5adffd6759f2ff9fe8a6ea599f6417b47f8492479bb, MD5 d0b04a9afa3f0d512a6225938ddf5526. Drive komz/APK: [REDACTED-DRIVE-LINK] (parent+size+MD5 terverifikasi). Install menimpa v89, jangan uninstall; sesudah install force-stop app sekali. Fallback v89/v87. Belum diuji HP.

### v91 — bind memo + present grid/snap + shadow ident 1.5x dimatikan (bisect)
- Tes v90: 2x guest 49,9 window 45,2 GPU busy 17,45 ms; 1.5x guest 52,4 window 46,4 GPU 14,4 tapi pacing waits 6,49 ms dropped 574, CAS dontcare cuma 34/7799, shadow ident 3931 skala 3x3; 1x guest 56,7 window 51,45 dropped 515. Nelliel: layar sendiri kadang flicker + tekstur flicker masih ada. Audit: flicker layar bukan CAS/aspect/Smart Enhance (dontcare 0,4% di 1.5x, aspect 4 transisi, enhance konstan) — tersangka fase present relatif yang drift; tekstur lokal tersangka mix Pintar/shadow ident 3x3.
- v91: (A) memo negatif bind tekstur (scan target/depth dilewati untuk deskriptor terbukti tak overlap; freshness tekstur tetap per bind), (B) grid slot present absolut + snap rect Hor+ <1 px ke full persis supaya CAS tanpa-clear aktif di 1.5x (letterbox tidak berubah), (C) shadow identity skala 3x3 (1.5x) dimatikan sebagai bisect (view umum texel identik; ident 1x/2x tetap). Semua ada kill-switch env + counter log. Native45/framegen/opacity 5%/label/Henshin/kredit/Maksimal tidak berubah.
- APK: `senran-kagura-estival-versus-pcse00787-importer91.apk`, versionCode 93, 28.313.927 byte, SHA-256 07f125cc86b492d7a8afeeddb26dc60925f75f2cd7943257b1255a2137b602a4, MD5 5bba952f966626985095c8dea4c3f2b6. Drive komz/APK: [REDACTED-DRIVE-LINK] (parent+size+MD5 terverifikasi). Install menimpa v90, jangan uninstall; sesudah install force-stop app sekali. Fallback v90. Belum diuji HP — FPS/GPU/flicker belum diklaim membaik. Tes 2x + 1.5x rute sama skala tetap, amati flicker layar vs tekstur terpisah, kirim log (mulai `build: importer91 vc93`) + perf CSV.

### v92 — hotfix black screen v91 (present grid dimatikan default)
- V91 black screen sesudah MAIN (tombol/HUD hilang, suara jalan): argumen `present_grid_due` tertukar urutan di window.c, thread window tidur praktis selamanya sebelum present. V92 membetulkan urutan + failsafe/clamp wait maks 1 periode, dan `RECOMP_PRESENT_GRID=0` default (due relatif v90) untuk konfirmasi playable; grid diperbaiki untuk bisect berikutnya. Bind memo/snap rect/shadow ident 1.5x mati dipertahankan.
- APK `senran-kagura-estival-versus-pcse00787-importer92.apk`, versionCode 94, 28.318.023 byte, SHA-256 1b24511a34e755b3224ef3cc076e1339732cb582c5ab3258e0e87564af734c71, MD5 e452b0a215cab2b82e7bc251c5cdc3f1. Drive komz/APK: [REDACTED-DRIVE-LINK] (parent+size+MD5 terverifikasi). Install menimpa v91, jangan uninstall; force-stop sekali. Fallback v90. Belum diuji HP. Tes MAIN/title/gameplay + tombol/HUD tampil, log mulai `build: importer92 vc94` + perf CSV.

### v93 — present grid aktif + scissor UI/teks
- Bukti v92: FPS naik (guest 55,6 di 2x Penuh), kedip 2D/UI/teks masih sering, kedip layar penuh saat GPU ~100% (median 96%, busy 17,2 ms), skill >700 draws 42,6 FPS.
- V93: present grid absolut ON (API named-arg anti tertukar + failsafe), alpha-scissor exact untuk draw HUD/2D, bounds cache key diperketat. Tanpa potong visual; Maksimal tetap utuh.
- APK `senran-kagura-estival-versus-pcse00787-importer93.apk`, versionCode 95, 28.318.023 byte, SHA-256 219e6edadaff55b470a3b76248ea587a57ec0c05e7cf1bc2c44d53c2588c325e, MD5 56d147ab8e236987664931d338c3b00c. Drive komz/APK: [REDACTED-DRIVE-LINK] (parent+size+MD5 terverifikasi). Install menimpa v92, jangan uninstall; force-stop sekali. Fallback v92. Belum diuji HP. Tes 1x/1,5x/2x skala tetap, kedip 2D vs layar penuh, skill ramai, log mulai `build: importer93 vc95` + perf CSV.

### v94 — hotfix black screen v93 (present grid OFF lagi)
- Tes v93: black screen sesudah MAIN tapi tombol/HUD/FPS terlihat; retry bisa masuk (intermittent/race). Log: present/overlay jalan 59/s, guest cuma 3 draws/frame, hud-scissor 0. Tersangka present grid ON mengubah fase boot.
- V94: present grid OFF default (cara v92), HUD alpha-scissor + bounds key dipertahankan, counter tetap.
- APK `senran-kagura-estival-versus-pcse00787-importer94.apk`, versionCode 96, 28.318.023 byte, SHA-256 9908959d1b91381e25d39aa95bffeb421012957e6eea37b7655c78415e6a3dbb, MD5 eb53b5f2dc9c4e82ff3010b0ff1fd47e. Drive komz/APK: [REDACTED-DRIVE-LINK] (parent+size+MD5 terverifikasi). Install menimpa v93, jangan uninstall; force-stop sekali. Fallback v92. Belum diuji HP. Tes MAIN berulang (intermittent), gambar+tombol+HUD, log mulai `build: importer94 vc96` + perf CSV.
- Tes gameplay v93: GPU% turun tetapi FPS juga turun dan v92 terasa lebih stabil; kedip tekstur 2D masih. Log menunjukkan kerja GPU per frame tidak turun (busy 18,1 vs 17,2 ms v92), GPU% turun karena frame selesai lebih sedikit per detik akibat pacing grid; hud-scissor 0. V94 (grid OFF) adalah tes bisect berikutnya sebelum v95.

## v95 (importer95, versionCode 97)
- Tes HP v94: grid OFF memulihkan FPS guest mendekati v92 (bin400-500 55,9 vs55,7; skill>700 41,3 vs42,6 rute lebih berat), GPU17,0ms/frame median92% >=95% 32,1% detik, dropped8,0%, kedip masih ada (Nelliel). MAIN sesi itu sukses, intermittent belum terbukti hilang.
- Perubahan v95 satu variabel: present margin -1000->0us (submit burst ditahan 1 refresh penuh, anti mailbox-replace frame UI/teks), grid tetap OFF, counter hud-scissor kumulatif. Visual tidak dipotong.
- Drive komz/APK: [REDACTED-DRIVE-LINK] -- install menimpa v94, jangan uninstall, force-stop sekali. Fallback v94. Belum diuji HP; jangan klaim kedip/FPS/GPU beres.

## v96 (importer96, versionCode 98)
- Tes HP v95: margin 0 regresi (dropped 12,2%, gap -6,5, skill 40,0/38,2). V96 margin kembali -1000us (v92/v94), grid tetap OFF, hoist invariant issue_draws + merge-evidence hanya RECORD_STATS. Visual tidak dipotong.
- Drive komz/APK: [REDACTED-DRIVE-LINK] -- install menimpa v95, jangan uninstall, force-stop sekali. Fallback v94 lalu v92. Belum diuji HP; jangan klaim kedip/FPS/GPU/black screen beres. Tes MAIN berulang + rute 2x Penuh Native60 skill ramai, log build importer96 vc98 + perf CSV.

## v97 (importer97, versionCode 99)
- Lowest diseimbangkan ulang dari log perangkat lemah: FXAA mati (bisa dinyalakan lagi satu-satu), cache tekstur 256 MB, effect layer 0,5x hanya jalan bila untungnya jelas, lean present + 2 inti besar dipertahankan. Render dinamis 0,75x/0,5x belum dibuat (arsitektur skala belum aman). Maksimal tidak dipotong.
- Default kontrol baru untuk install bersih/reset: mode Mobile, ukuran tombol 100%, opacity 50%. Setting yang sudah tersimpan tidak ditimpa.
- SYSTEM launcher: "Upload logs ke Drive" + "Buka folder logs Drive". Folder komz/logs public untuk dilihat/diunduh saja. Upload otomatis lewat endpoint pemilik belum live di build ini (URL endpoint belum dimasukkan); akun pemilik folder bisa memilih folder komz/logs sekali lewat pemilih folder, sesudah itu upload jalan dan log lama HP yang sama diganti. Bundle berisi session log + perf CSV terbaru + metadata; foldernya public, jadi siapa pun dengan link bisa mengunduh log itu.
- Drive komz/APK: [REDACTED-DRIVE-LINK] -- install menimpa v96, jangan uninstall, force-stop sekali. Fallback v96. Belum diuji HP; FPS perangkat lemah belum diklaim membaik.

## v98 (2026-12-17)
- Endpoint Upload logs ke Drive sudah live di build ini (importer98, versionCode 100): SYSTEM -> "Upload logs ke Drive" langsung mengupload bundle session log + perf CSV + metadata ke folder public komz/logs/<chipset>/importer98-vc100/ tanpa memilih folder; log lama HP yang sama diganti sesudah upload sukses (batas endpoint 1 upload/menit/HP). Folder logs public: siapa pun dengan link bisa melihat/mengunduh log.
- Isi v97 dipertahankan: Lowest rebalance + default kontrol fresh/reset Mobile, ukuran 100%, opacity 50%.
- Drive komz/APK: [REDACTED-DRIVE-LINK] -- install menimpa v97, jangan uninstall, force-stop sekali. Fallback v97 lalu v96. Belum diuji HP; FPS perangkat lemah belum diklaim membaik.

## v99 (2026-12-17)
- Tahap mapped-buffer 0-1: probe Vulkan BDA diperbaiki (feature dibaca lewat jalur yang benar) dan log mencatat BDA/uniform standard layout/external memory/AHardwareBuffer/tipe memori. Counter baru di session log + perf CSV mengukur memcpy/upload vertex/index/LDST/uniform, clean reuse vs dirty, small vs large, push uniform, dan cache hit/miss/evict/fallback; ikut terupload lewat Upload logs ke Drive.
- Cache mapped eksperimental (Display launcher + in-game, default MATI): cache persisten 8 MiB khusus index buffer guest verbatim 1 KiB-1 MiB, kunci alamat+ukuran+hash isi, eviction LRU dengan guard 8 frame, fallback otomatis ke ring index lama. Mati = jalur v98. Gambar tidak dipotong dan Maksimal/Lowest tidak memaksanya. Ini baru satu tipe data, belum setara Double Buffer Vita3K; FPS belum diklaim naik sebelum A/B HP.
- Keterangan kontrol: tampil sekali saat launcher pertama dibuka sesudah update/install (ID/EN mengikuti bahasa UI, tombol Mengerti/Got it), bisa dibuka lagi dari KONTROL/tab Controls launcher dan Controls in-game. Isinya mapping Mobile aktual (Attack=Square, Heavy=Triangle, Dash=Circle, Jump/Loncat=X, Skill 1/2, Secret, Henshin, Aerial, Block, Lock/Limit, joystick/kamera/touchscreen/menu), makro bawaan, dan custom macro aktual (label + kombinasi tombol) atau cara membuat/mengeditnya bila belum ada.
- Setting in-game kini deskripsi inline di bawah tiap setting di semua HP seperti T612/G80, termasuk T820; panel deskripsi kanan dihapus. HUD tidak lagi menimpa pause setting/legend (preview HUD hanya saat edit posisi HUD), setting HUD tidak berubah.
- Drive komz/APK: [REDACTED-DRIVE-LINK] -- install menimpa v98, jangan uninstall, force-stop sekali. Fallback v98. Tes A/B rute sama: Cache mapped MATI upload log, lalu NYALA upload log (T612 1x Lowest, T820 2x Penuh Native60), jangan ubah setting tengah sesi; cek juga legend sekali/buka lagi, custom macro, setting inline, dan HUD sesudah resume.

## v100 (2026-12-17)
- Fix Cache mapped: transfer buffer upload index cache kini di-cycle (backing terpisah selama copy GPU lama in-flight); v99 memakai backing yang sama berulang sehingga index cache korup dan geometri meledak di T612. Cache tetap default MATI dan bisa dinyalakan live untuk A/B; belum diklaim beres/FPS naik sebelum tes HP.
- Mode thread baru "Normal+audio stabil" (Display launcher + in-game, berlaku setelah restart; Reset ke Lowest kini memakainya, pilihan lama tidak ditimpa): kecepatan Normal dipertahankan, thread audio CRI dilindungi ke semua inti besar, dan audio asli ditabung terbatas (maks +60 ms) saat frame drop. Mode Normal dan 2 inti besar tetap tersedia sebagai rollback. Suara belum diklaim beres sebelum tes T612/G80.
- Label fitur upload kini "Upload log" dan "Buka folder log" tanpa kata Drive di label/deskripsi/dialog; tujuan, folder, endpoint, dan peringatan public tidak berubah.
- Drive komz/APK: [REDACTED-DRIVE-LINK] -- install menimpa v99, jangan uninstall, force-stop sekali. Fallback v99 dengan Cache mapped MATI, lalu v98. Tes T612 rute sama Cache mapped NYALA + Normal+audio stabil lalu Upload log; G80 Reset ke Lowest rute ramai lalu Upload log.

## v101 (importer101, versionCode 103)
- Audio tanpa kedip: mode Normal+audio stabil penempatannya persis Normal (CRI tidak masuk inti render), banking maks 40 ms, sambungan pad dihaluskan decay+fade-in. Tombol Henshin menjadi Tenshin (label kustom tidak diubah). Hash Cache mapped 8-lane paralel, cache tetap default mati.
- APK 28.334.407 byte, SHA-256 8e28d4f1eded4fdafca58da3532eb18dbe72fa4b1f083d5473dcbe919147edda, MD5 6dd5f05df832813a8c02106e0b27e861. Drive komz/APK: [REDACTED-DRIVE-LINK] Install menimpa v100, jangan uninstall, force-stop sekali. Fallback v100 Normal + Cache mapped mati. Belum diuji HP; jangan klaim audio/FPS beres.

## v102 (importer102, versionCode 104)
- Backend audio Cubeb (callback ring sampel asli, tanpa silence top-up/banking) pilihan SDL/Cubeb di launcher + in-game, default Cubeb, berlaku setelah restart; SDL fallback v6 persis. Mode thread Normal+audio stabil pensiun: default/Reset ke Lowest = Normal, nilai tersimpan 2 dimigrasi ke Normal.
- Performa: Cache mapped tahap 2 (gate sama, default mati) menambah bundle vertex stream besar berulang di buffer GPU persisten 16 MiB selain index 8 MiB; counter vtx_* di perf CSV. Visual/Maksimal tidak dipotong.
- UI setting launcher awal seragam in-game (panel navy, tab, aksen amber, baris ringkas + deskripsi inline); preset hanya di Performa, tidak double di Grafik.
- APK 28.404.195 byte, SHA-256 3114367a7aca0a773fc25f557d24b60db69921ea1635e1ac3fe41160d1aa1ee6, MD5 686c15ddcd32d3d5fd4793ad7db9f2c4. Drive komz/APK: [REDACTED-DRIVE-LINK] Install menimpa v101, jangan uninstall, force-stop sekali. Fallback v100 Normal + Cache mapped mati. Belum diuji HP; jangan klaim audio/FPS/layout beres.

## v103 (importer103, versionCode 105)
- Tuning Cubeb dari log v102 T612 (20 ms/60 ms masih 225 short callback, kresek berkurang tapi belum bersih): setting Latensi audio Rendah 20/60 ms (bentuk v102), Seimbang 40/90 (default), Stabil 40/120 (Reset ke Lowest menulis Stabil), berlaku setelah restart; fade-out/in ~5 ms di shortfall/resume, producer hysteresis 20 ms + slice <=20 ms, log stats audio tiap 5 detik. Tanpa silence top-up/banking/tail replay; SDL fallback v6 persis; thread Normal.
- Performa jalur default (nyala, bukan default-off): ring dedup dalam batch — stream vertex >=16 KiB / index >=4 KiB berulang yang byte-nya identik persis (memcmp) memakai ulang snapshot ring, melewati memcpy + ruang upload repetisi. Counter dedup di log gpu mapped + perf CSV. Cache mapped stage 2 tetap default mati untuk A/B. Visual/Maksimal tidak dipotong. Baseline v102 T612 yang harus dikalahkan: FPS 30/24,3/20,15/18,9/18,75 per bin draw.
- APK 28.408.291 byte, SHA-256 620c0a7dcdecc6245b85707bd37c15385c872928bbbf9df238b64d840d453776, MD5 4a7292245266a37224d72fb7cf7a7cf0. Drive komz/APK: [REDACTED-DRIVE-LINK] Install menimpa v102, jangan uninstall, force-stop sekali. Fallback v102 Cubeb + Cache mapped mati, lalu v100 Normal + Cache mapped mati. Belum diuji HP; jangan klaim audio/FPS/kedip beres.

## v104 (importer104, versionCode 106)
- Minor: ring dedup memcmp v103 default MATI (opt-in RECOMP_RING_DEDUP=1). Bukti T612: dedup 2,7-6,8 ms/frame saat ramai, patah-patah makin parah; counter dedup di log/CSV harus 0.
- Opsi thread ketiga kembali: Penempatan thread = Normal / 2 inti besar / Normal+audio stabil (launcher + in-game, ID/EN, berlaku setelah restart, default Normal). Mode ketiga v104: thread CRI Atom AudioOut + CRI Server Manager dipin ke inti besar selain inti aq/render (selain inti window/present juga bila >=3 inti besar) + nice -5 best-effort tercatat di log; di 2 inti besar guest single-core berbagi inti non-aq. Beda dari v100 era SDL (suara aman tapi kedip karena CRI masuk inti aq): inti aq kini terlarang untuk CRI. Tanpa banking/tail replay.
- Backend SDL/Cubeb + Latensi audio v103 dipertahankan; default backend tidak diubah. Shortfall Cubeb 0 di v103 bukan bukti suara aman (koreksi Nelliel: suara aman saat kedip adalah era SDL mode ketiga).
- Tes T612 rute ramai sama Cache mapped mati, Upload log tiap sesi: A) Normal+audio stabil + Cubeb Stabil; B) Normal+audio stabil + SDL; banding kresek/kedip/patah/FPS + baris place audio-stabil v104. Install menimpa v103, jangan uninstall, force-stop sekali. Fallback v102 Cubeb Cache mapped mati, lalu v100 Normal Cache mapped mati.

## v105 (importer105, versionCode 107)
Fokus T820 lebih ringan; T612 v104 dipertahankan (mode Normal+audio stabil SDL suara aman/tanpa kedip). Memory mapping: Cache mapped stage2 index+vertex bundle masih default OFF, belum phone-proven ON; v105 stage3 menambah validasi generation guestwatch (tanpa hash penuh pada clean hit, dirty=ring+re-arm, fallback hash bila gwatch mati) dengan counter gen hit/dirty/hash-avoided. Target berikut shadow persisten+generation/dirty+uniform BDA seperti Vita3K. Tes T820 2x Penuh Native60 rute sama cache OFF vs ON (geometri dulu), Upload log tiap sesi. Install menimpa v104, jangan uninstall, force-stop sekali; fallback v104. Drive: [REDACTED-DRIVE-LINK]

## v106 (importer106, versionCode 108)
Uniform BDA-equivalent (BDA sejati tidak bisa lewat SDL_GPU opaque): split SA 1024B + tail (vertex 512B/fragment 256B tanpa stream) push independen, bagian tak berubah dilewati, RECOMP_UNIFORM_SLIM=0 fallback v105. Cache tuning: budget index 2MiB/vertex 6MiB, min index 4KiB/vertex 32KiB, admission fingerprint sighting kedua tanpa protect pertama, false-dirty re-protect, counter protect/false-dirty/RAM attribution + uni-bda. Cache mapped tetap default OFF. APK 28.416.483 byte SHA-256 87e23e6c314adaed29d9feb15dde9f6aeb3eeaa6c566bad728b58f172004479a MD5 2d1704f0ab200eb4be7b5987585eb227. Drive: [REDACTED-DRIVE-LINK] Install menimpa v105, jangan uninstall, force-stop sekali; fallback v105 cache OFF. Tes T820 rute sama cache OFF lalu ON, Upload log tiap sesi; belum diuji HP, FPS tidak diklaim.

## v107 (importer107, versionCode 109)
Stabilisasi T820: Cache mapped default nyala hanya di perangkat 4+ inti besar bila belum pernah memilih (bukti v106 repeat 1185->8, dropped 780->526); perangkat 2 inti besar tetap mati, pilihan tersimpan selalu menang. Toggle baru Diagnostik hitch (Performa launcher + in-game, default mati, berlaku restart): catat penyebab frame >25 ms + thread menunggu apa ke Upload log; sesi lebih berat, FPS tidak bisa A/B. Tombol macro bawaan baru Frantic = R+Triangle (Mobile/Macro, ikon lingkaran abu-abu Nelliel, label/opacity/edit sama tombol lain, ada di legenda kontrol); layout/label/macro kustom tidak berubah. APK 28.506.595 byte SHA-256 936cf01d92e49e0b38132ad0bed50b334db552d679e9555f180b740ffcc1e7fa MD5 eacaee51eadd767579e00af2dbe08cad. Drive: [REDACTED-DRIVE-LINK] Install menimpa v106, jangan uninstall, force-stop sekali; fallback v106. Tes T820 rute sama: diagnostik mati dulu (FPS/kedip/Frantic, Upload log), lalu diagnostik nyala + restart rute ramai (Upload log), lalu matikan lagi. Belum diuji HP; FPS/kedip tidak diklaim beres.

## v108 (importer108, versionCode 110)
Geser kamera layar penuh seperti J-Stars (permintaan Nelliel): setting baru Area kamera (Kontrol launcher + Controls in-game) default **Layar penuh** — geser di mana pun yang bebas untuk kamera di semua mode sentuh (Emulator/Macro/Mobile), bahkan saat tombol disembunyikan. Tombol/menu dan joystick kiri melayang Mobile tetap prioritas, ketukan singkat tetap sentuhan layar Vita untuk menu, sensitivitas kamera tetap 25-300% default 100%. Pilihan **Sisi kanan saja** mengembalikan area kotak lama. Legenda kontrol diperbarui ID/EN dan tampil sekali sesudah update; layout/macro/label/opacity kustom tidak berubah. APK 28.510.691 byte SHA-256 c892d7c37f3b010bc0d3637d2a359331990e320cb8bac8fd0cd721f70ec8355b MD5 93100c9c9715d2a6f1c649f3f68ae0b6. Drive: [REDACTED-DRIVE-LINK] Install menimpa v107, jangan uninstall, force-stop sekali; fallback v107. Tes: geser kamera dari kiri atas/tengah/kanan bawah yang bebas, sambil joystick/tombol dipegang, ketukan menu, lalu Upload log. Belum diuji HP; kamera/FPS tidak diklaim beres.

## v109 (importer109, versionCode 111)
Setting disederhanakan ala J-Stars + skin mockup (tekstur/logo Nelliel) di in-game dan launcher: tab Display/Performa/Game/Kontrol/Bantuan, label kiri `< nilai >` kanan, baris langka/duplikat disembunyikan tanpa menghapus nilai/fungsi, preset hanya di Performa. Wording visible kini **Tombol Mobile** (ID) / **Control mobile** (EN), tanpa "Legend/Keterangan kontrol". Editor layout fullscreen: drag, tap pilih cincin emas, `- nama 100% +`, Reset/Cancel/Save (Cancel memulihkan posisi+skala persis; label/macro/opacity tidak disentuh). Setting baru Ikut analog (Tetap/Radius/Bebas, default Tetap = v108, terpisah dari deadzone), default Mobile baru dari screenshot Nelliel hanya untuk fresh/reset (layout kustom tersimpan tidak ditimpa), Shader prewarm di Performa (cache persisten+progres+async-add, antrean dibatasi 16 di perangkat 4 GB), penempatan thread **Dinamis** (hysteresis+prioritas audio CRI; 2 inti besar = audio stabil v104 persis; Reset ke Lowest menulis Dinamis, default tetap Normal, mode lama tetap fallback). Invarian v108 utuh (visual/Maksimal, mailbox+2 margin -1000 grid OFF, Cache/diagnostik default, Frantic, Tenshin, kamera layar penuh). APK 28.809.778 byte SHA-256 c914aa2a74ac5caab7108ae58679c5ccdf2463d41721e0225fbfd7bdd0052abb MD5 594dad75e0869709b13c12dc875a064c. Drive: [REDACTED-DRIVE-LINK] Install menimpa v108, jangan uninstall, force-stop sekali; fallback v108. Belum diuji HP; FPS/editor/analog/shader/Dinamis tidak diklaim beres.

## v110 (importer110, versionCode 112)
Empat slider Smart Enhance (Saturasi/Ketajaman/Kontras/Kecerahan) tampil lagi di Display in-game + launcher, bisa digeser jadi Kustom, nilai tersimpan utuh. Background seigaiha/ombak/awan/sakura di belakang setting dihapus (gelap polos bersih) in-game + launcher + editor; logo header setting diganti judul teks lama. Elemen UI dari gambar tekstur Nelliel dipakai semaksimal mungkin: frame sudut emas + tali/rope + strip tepi + ribbon di panel, tab aktif/inaktif, banner section, plate Resume/Off/On/checkbox/Vertical-Horizontal/Capture/Quit, slider track+knob sakura. Fix analog: Ikut analog Tetap/Radius/Bebas kini dibaca segar tiap jari mendarat dan langsung berlaku sentuhan berikutnya (Tetap = base diam di titik sentuh, knob saja bergerak; Radius terbatas; Bebas mengikuti), tercatat di log. APK 29.043.250 byte SHA-256 abfa87e8023fd6f72a57a5a572dfb6ab096fcf90d1d35a0c3f309e24376855f2 MD5 abcdb173d2beb77ed74626db840c96d1. Drive: [REDACTED-DRIVE-LINK] Install menimpa v109, jangan uninstall, force-stop sekali; fallback v109. Belum diuji HP; slider/backdrop/plate/analog/FPS tidak diklaim beres.

## v111 (importer111, versionCode 113)
Setting in-game dipoles seperti v109 tapi background di belakang kotak setting transparan (game terlihat di sekeliling panel semi-opaque): tab sama lebar, plate Lanjut/Jeda/footer tidak terpotong, Mode warna Standar/Vivid/Sinematik/Kustom satu baris apa adanya, nilai slider pill sendiri di kanan track (tidak tertutup knob), empat slider Smart Enhance tetap tampil/bisa diedit, tekstur plate 9-slice/track 3-slice/knob-checkbox-sudut frame-rope-ribbon aspect asli/strip tepi di-tile (tidak stretch/terpotong). Launcher/APK-start kembali gaya v108 (panel navy, pill amber) dan logo Senran Kagura di launcher dihapus (judul teks; aset logo/skin launcher tidak masuk APK), daftar setting sederhana + Tombol Mobile/Control mobile + import/SYSTEM/Upload log/credits/bahasa tetap. Invarian v110 utuh (judul teks, fix analog, editor, shader prewarm cap, Dinamis, Frantic/Tenshin, kamera layar penuh, visual/Maksimal, mailbox+2 margin -1000 grid OFF, Cache/diagnostik default, audio T612). APK 28.367.261 byte SHA-256 6a10176d941a2102544e7153e33d399890716416d108524b00d2e926a6805c35 MD5 7f04c6e6cf16b25d63d0c000c397cb2d. Drive: [REDACTED-DRIVE-LINK] Install menimpa v110, jangan uninstall, force-stop sekali; fallback v110. Belum diuji HP; polish/backdrop/tekstur/launcher/FPS tidak diklaim beres.

## Update v112 (1.00-importer112, versionCode 114)

- **Efek** (Display, in-game + launcher): Penuh / Dikurangi / Mati.
  Dikurangi = efek transparan besar setengah resolusi + partikel kecil
  separuh. Mati = draw efek transparan yang dites kedalaman dilewati;
  karakter, dunia, UI dan dialog tetap (bagian transparan karakter/dunia
  bisa ikut hilang di Mati).
- **Bayangan** (Display): Asli / Setengah / Mati. Setengah = bayangan
  diperbarui tiap dua frame. Mati = tanpa bayangan, pass bayangan
  dilewati. Preset Lowest menulis Efek Dikurangi + Bayangan Mati +
  thread Dinamis; tiap item bisa diubah sesudahnya. Maksimal memaksa
  Efek Penuh + Bayangan Asli tanpa menghapus pilihan tersimpan.
- **Thread Dinamis** kini penuh termasuk tepat 2 inti besar: thread
  tersibuk dipindah ke inti besar, thread ringan diusir ke inti kecil,
  audio CRI/Cubeb prioritas -16 best-effort, aq/render/window dilindungi.
- **Cheat**: tidak ada cheat bawaan HP/SP/uang/unlock yang terbukti untuk
  game ini, jadi tidak ada sakelar palsu. Impor file VitaCheat `.psv`
  milikmu di launcher (Display > Cheat); sakelarnya tampil di dalam game
  (Game > Cheat), semua mati secara default.
- **Driver kustom/PanVK**: fitur Vulkan opsional dinegosiasi mengikuti
  probe. Bila driver kustom gagal membuat device dan retry sistem di
  proses yang sama gagal juga, game keluar ke launcher (bukan layar
  hitam); Main berikutnya pilihan driver direset dan memakai driver
  sistem di proses segar, dengan pesan ID/EN.
- Install menimpa v111, jangan uninstall, force-stop sekali. Fallback
  v111. Belum diuji HP; FPS/visual/PanVK tidak diklaim beres.

## Update v113 (1.00-importer113, versionCode 115)

- **Cheat bawaan** (launcher Cheat + in-game Game > Cheat, ID/EN, semua
  mati secara default): **HP tak terbatas** (HP diisi penuh tiap frame
  selama hidup; serangan sekali bunuh tetap bisa membunuh), **SP tak
  terbatas** (scroll ninja gauge tetap penuh), **Zeni maksimum**
  (9.999.999, ditulis di memori saja, game sendiri yang menyimpan).
  Offset terbukti dari eboot PCSE00787 1.00 sendiri dan dijaga sanity
  check; yang dinyalakan dicatat di log. Simpan salinan save dulu.
- Tidak ada unlock-all: bitfield progress bersama misi/completion,
  tidak aman disetel semuanya.
- Impor file VitaCheat `.psv` tetap ada, semua mati sesudah impor.
- Efek/Bayangan/Dinamis/PanVK dan semua invarian v112 utuh.
- Install menimpa v112, jangan uninstall, force-stop sekali. Fallback
  v112. Belum diuji HP; cheat/FPS/visual tidak diklaim beres.

## Update v115 (1.00-importer115, versionCode 117)

- **Thread Dinamis saja yang berubah** (Normal dan Normal+audio stabil
  persis sama seperti v114). Dari log G85 v114: di Dinamis aq sendirian
  di cpu6 sedangkan window/GpuFunc/CpuFunc/display/CRI dan semua thread
  movable menumpuk di cpu7, monitor hampir tidak pernah memindah apa
  pun; Normal lebih baik karena GpuFunc/CpuFunc dapat kedua inti besar.
- **2 inti besar (G85/G80/T612) Dinamis**: aq cpu6, window cpu7, CRI
  audio tetap di luar aq dengan prioritas -16, GpuFunc/CpuFunc mulai di
  kedua inti besar dan monitor boleh memindah yang tersibuk ke inti
  besar yang lebih dingin (hysteresis + cooldown, tercatat di log),
  thread movable ringan mulai di inti kecil dan hanya yang tersibuk
  (>=15%) dipromosi ke inti besar non-aq.
- **>=4 inti besar (T820) Dinamis**: aq/window/GpuFunc/CpuFunc masing-
  masing inti besar sendiri, thread movable mulai di inti kecil lalu
  yang tersibuk dipromosi ke inti besar sisa, audio di luar aq/window.
- **Knob slider**: backing oval di belakang bunga dihilangkan, hanya
  medali bunga bulat yang tampil; target sentuh dan nilai slider sama.
- Cheat bawaan/impor .psv, Efek/Bayangan, setting transparan, launcher
  tanpa logo, slider Smart, editor, analog, shader prewarm, Frantic,
  Tenshin, kamera penuh dan semua invarian v114 utuh.
- Install menimpa v114, jangan uninstall, force-stop sekali. Fallback
  v114. Belum diuji HP; FPS/audio/slider tidak diklaim beres. Tes G85:
  rute/setting sama, restart tiap mode Normal vs Dinamis, Upload log
  tiap run, banding FPS crowded + audio.

## Update v116 (1.00-importer116, versionCode 118) — prototipe sub-1x Lowest

- **Render 3D** baru (launcher Grafik > Render 3D, tab Display, dan
  in-game Display > Render 3D): **1x (mati)** / **3D 0,75x** /
  **3D 0,5x**. Dunia 3D dirender 720x408 (0,75x) atau 480x272 (0,5x)
  lalu di-upscale; **UI, HUD dan tulisan tetap 1x** (960x544), present/
  post/sentuh/Hor+ sama seperti v115 (tanpa crop, tanpa gepeng).
- **Preset Lowest kini menulis 3D 0,75x** (pengguna Lowest lama yang
  belum punya setting ini mendapatkannya sekali; sesudah itu pilihan
  satu-satu persisten). Di luar Lowest default mati. **Maksimal (dan
  Vita3K-like) memaksa 1x** tanpa menghapus pilihan tersimpan.
- Hanya aktif di render scale 1x pada scene gameplay berat. Movie/
  cutscene, menu/title, dialog dan scene ringan tidak disentuh; batch
  yang tidak aman (stencil tulis, partikel titik 3D, fetch warna,
  query visibilitas, scene terbelah antar-flush, readback depth) jatuh
  utuh ke jalur 1x v115. Log `gpu sub3d:` per detik menunjukkan grup/
  draw 3D/UI dan alasan fallback, jadi prototipe yang tidak jalan
  kelihatan dari log.
- Kompromi visual: 3D lebih lembut (0,5x lebih lembut lagi); efek
  transparan besar tetap layer 0,5x Efek Dikurangi seperti v115.
  Bayangan Asli/Setengah: pass bayangan tetap 1x (Lowest = Bayangan
  Mati).
- Dinamis v115, Normal/audio stabil, cheat HP/SP/Zeni + impor .psv,
  Efek/Bayangan, slider medali, dan semua invarian v115 utuh.
- APK 28.391.837 byte SHA-256
  6e9b8874ecb63e837cb0242edf11c2f2889b441bf4472bfd2dc5be4f257ba7b5
  MD5 76125f5cfaece1cb8b0bbf52a567989c. Drive komz/APK:
  [REDACTED-DRIVE-LINK]
  Install menimpa v115, jangan uninstall, force-stop sekali. Fallback
  v115 (15RyPE91OGfZUC4ztelLig7ZfCbCLBWZV). **Belum diuji HP; FPS/
  visual tidak diklaim beres.**
- Tes G85: rute/karakter/setting sama persis (Lowest, Native 30, Efek
  Dikurangi, Bayangan Mati, Dinamis, aspek sama), restart tiap run,
  hanya Render 3D yang berubah: (a) 1x, (b) 0,75x, (c) 0,5x. Upload
  log tiap run + screenshot HUD/tulisan (harus tetap tajam), 3D
  (kelembutan), title/menu/movie (harus sama). Banding FPS crowded,
  GPU scene/window, baris `gpu sub3d:`, audio underrun, present
  dropped/repeat.

## Update v117 (1.00-importer117, versionCode 119) — loader MODS + fix Render 3D

- **MODS** baru di launcher **TAMPILAN > MODS** (tepat sesudah Cheat,
  ID/EN): impor mod **.zip** berisi file data seperti di app0 (mis.
  `data/...`), boleh dibungkus satu folder yang berisi `mod.json`,
  atau diawali `app0/` / `PCSE00787/`. `mod.json` opsional:
  `{"name","version","author","description"}`; tanpa manifest nama
  diambil dari nama file zip.
- Mod baru **default MATI**. Di dialog MODS bisa nyala/mati, prioritas
  naik/turun (atas menang bila dua mod mengubah file yang sama), dan
  hapus. Semua perubahan berlaku **mulai Main berikutnya**. Daftar mod
  juga tampil read-only di dalam game (**Game > MODS**).
- Mod menang atas lapisan data update; **file game asli tidak pernah
  ditimpa** (mod hanya lapisan di atasnya, mematikan/menghapus mod
  mengembalikan game persis seperti semula). File kode
  (`eboot.bin`, `sce_module/`, `.self/.suprx/.elf/.sprx`), jalur
  zip-slip, entri duplikat, dan zip terlalu besar ditolak tanpa
  memasang apa pun. Impor ulang mod yang sama memperbaruinya dengan
  keadaan nyala/mati + prioritas dipertahankan. Mod bisa merusak
  game/save — simpan salinan save dulu.
- **Fix Render 3D v116 yang tidak pernah aktif**: gate lama
  membandingkan lebar stride frame (1024) dengan lebar terlihat
  (960), jadi 0,75x/0,5x selalu fallback (terbukti di log G85+T820:
  groups 0,00, fallback scale ~1/frame). Kini gate memakai ukuran
  terlihat dan Render 3D jalan di render scale 1x/1,5x/2x: dunia 3D
  720x408 (0,75x) / 480x272 (0,5x) di-upscale, UI/HUD/tulisan tetap
  skala render pilihanmu (1x di Lowest, 2x bila Render 2x).
  **Maksimal tetap memaksa Render 3D 1x.** Movie/menu/title/scene
  ringan tidak disentuh. Log `gpu sub3d:` kini membuktikan aktivasi
  (`sub3d ACTIVE`, groups/frame) atau menyebut alasan fallback persis.
- Dinamis, Normal/audio stabil, cheat, Efek/Bayangan, slider medali,
  dan semua invarian v116 utuh.
- APK 28.416.413 byte SHA-256
  7af510309179b02171904beaa822b2c29448c37235be19c4baadde7db98106b0
  MD5 2f377b952745525bb38139d746ad4d6c. Drive komz/APK:
  [REDACTED-DRIVE-LINK]
  Install menimpa v116, jangan uninstall, force-stop sekali. Fallback
  v116. **Belum diuji HP; mod/FPS/visual tidak diklaim beres.**
- Tes: (1) impor zip mod kecil di TAMPILAN > MODS -> tampil MATI ->
  nyalakan -> Main -> cek efek + Game > MODS + Upload log; matikan/
  hapus -> Main -> kembali semula. (2) G85 Lowest rute sama Render 3D
  1x/0,75x/0,5x restart tiap run + Upload log + screenshot HUD/3D/
  movie. (3) T820 Render 2x + Render 3D 0,5x vs 1x rute sama + log.

## Update v118 (1.00-importer118, versionCode 120) — mod file di dalam Chunk

- Mod kini juga bisa mengganti file yang ada **di dalam**
  `tpk/ChunkXX.tpk`, bukan hanya file utuh app0. Isi zip mod memakai
  path internal game, misalnya
  `Model/Playable/pl01_00/pl01_00_H.cat` (boleh bersama `mod.json`
  seperti biasa, impor di **TAMPILAN > MODS**, default MATI,
  prioritas + nyala/mati sama seperti v117, berlaku mulai Main
  berikutnya, file game asli tidak pernah ditimpa).
- **Ukuran file mod harus persis sama dengan entri aslinya** — CAT
  hasil rebuild dipad (padding) sampai ukuran entri asli
  (contoh `pl01_00_H.cat` 792.000 byte, `pl01_00_L.cat` 259.520
  byte). Ukuran beda = mod entri itu ditolak, game memakai data
  asli, dan log menyebut alasannya:
  `repatch chunk: refused ... size mismatch` beserta ukuran asli
  yang dibutuhkan. Entri dari chunk update/DLC yang belum diimpor
  (mis. Chunk16) juga ditolak dengan log, bukan crash.
- Log bukti saat Main dengan mod nyala:
  `repatch chunk: Model/... overlays Chunk00+<offset> (<ukuran> bytes)`,
  ringkasan `repatch chunk: N per-entry overlay(s) active`, dan
  `overlaying ... first read` saat game benar-benar membaca entri
  itu. Mod menang atas lapisan update; mematikan/menghapus mod
  mengembalikan model asli.
- Semua v117 utuh (loader MODS, fix Render 3D, Dinamis, cheat,
  Efek/Bayangan, UI/kontrol). APK 28.424.605 byte SHA-256
  377ebdfd07c2b9bf1072996a468b2703e561620957235f1de0808409b1f43cfa
  MD5 0c7a6e61c604e1e096012e917570629c. Drive komz/APK:
  [REDACTED-DRIVE-LINK]
  Install menimpa v117, jangan uninstall, force-stop sekali.
  Fallback v117. **Belum diuji HP; mod model/FPS/visual tidak
  diklaim beres.**
- Tes: impor zip `mod.json` + `Model/.../*.cat` ukuran persis ->
  nyalakan -> Main -> cek model Ikaruga berubah + Upload log
  (baris `repatch chunk:`); matikan -> Main -> model asli kembali;
  coba CAT ukuran salah -> model asli + log `refused ... size
  mismatch`.
