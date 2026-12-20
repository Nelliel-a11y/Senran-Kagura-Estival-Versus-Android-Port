# Free Battle v120 — integrasi (untuk agen UI SetupActivity)

Implementasi selesai & teruji host: `src/org/projectnativ/app/FreeBattleStore.java`
(murni Java, pola ModStore) + `host/org/projectnativ/app/FreeBattleStoreTest.java`
(23 checks, 0 failed). UI selesai 2026-12-18 di v120 (TAMPILAN sesudah MODS, default mati,
isolasi save default nyala, backup sebelum Main + dialog pulihkan).
Yang belum: tes HP. Tidak ada perubahan native/build_apk yang dibutuhkan;
overlay memakai loader mod chunk v118 yang sudah ada.

## Cara kerja singkat

Free Battle = arena Shinobi Girl's Heart misi 1 dari karakter pemain yang
dipilih, dengan 3 field data dipatch di overlay mod `005-freebattle`:

- stage: `Binary/Mission/arcade.bin`, unit misi `player*5`, i16@+0x10
  (terbukti: getter fn_810808b2, CGameScene memuat bg%02d dari nilai ini)
- musuh boss: `Placement/pl<player>/ac000.cat`, record leaf0 satu-satunya
  yang bukan spawn pemain, i16@+40 dan +48 (id karakter 0..24)

File diekstrak dari data impor pengguna sendiri (00-update didahulukan,
selain itu entri Chunk app0), ukuran sama persis, app0 tidak ditulis.
Matikan/hapus overlay = game kembali persis asli. Berlaku mulai Main
berikutnya. Bukti lokal: 25 pemain semua berhasil di data asli; diff
Ikaruga vs Miyabi bg12 tepat 3 byte (1 stage + 2 boss); harness
`repatch.h` asli atas fs hasil generate mencetak:

```
repatch: mod 1/1 "005-freebattle" on (...)
repatch chunk: Binary/Mission/arcade.bin from mod "005-freebattle" overlays Chunk00+889714304 (38272 bytes)
repatch chunk: Placement/pl01/ac000.cat from mod "005-freebattle" overlays Chunk05+30669056 (3392 bytes)
repatch chunk: 2 per-entry overlay(s) active, 0 refused (...)
repatch chunk: overlaying Binary/Mission/arcade.bin (...) first read ...
```

## UX yang dibutuhkan (persis ini)

Satu bagian "FREE BATTLE" di Pengaturan (saran: SISTEM atau menu baru,
default MATI):

1. Toggle `Free Battle` (default off).
2. Pilihan `Karakter` — 25 nama `FreeBattleStore.CHAR_NAMES`
   (Asuka..Kafuru). Ini karakter yang dimainkan (dipaksa misi) sekaligus
   penentu arena; label jujur: "Karakter (arena Girl's Heart misi 1-nya)".
3. Pilihan `Musuh` — 25 nama yang sama.
4. Pilihan `Stage` — `FreeBattleStore.STAGES` (bg00..bg17, bg21..bg26;
   hanya stage yang dipakai misi). Label "Stage bg12" dsb; nama tempat
   belum terpetakan, jangan mengarang nama.
5. Toggle `Isolasi save` (default ON disarankan) + teks peringatan di bawah.
6. Teks cara main: "Nyalakan, lalu Main > Shinobi Girl's Heart > pilih
   karakter yang sama > misi 1. Musuh & stage diganti; zako/wave dan
   cerita misi tetap bawaan misi itu."

Perilaku:

- Setiap perubahan pilihan saat toggle ON: panggil
  `new FreeBattleStore(fs).apply(player, enemy, stage)`, tampilkan
  `result.logLine()` ke log/toast; IOException -> toast pesan errornya,
  pilihan lama tetap berlaku (overlay lama utuh).
- Toggle OFF: `store.disable()`. (Hapus total tidak wajib di UI;
  `store.clear()` tersedia.)
- Saat launcher dibuka: inisialisasi UI dari `store.current()`
  (present/enabled/player/enemy/stage), bukan hanya dari settings,
  supaya sinkron kalau mod dimatikan lewat halaman MODS.
  Catatan: folder `005-freebattle` akan tampil di daftar MODS sebagai
  "Free Battle (otomatis)" dan bisa dimatikan dari sana; itu tidak
  masalah, `current()` membaca keadaan sebenarnya.
- Simpan pilihan terakhir di settings (kunci bebas, saran
  `freebattle_player/enemy/stage/isolate`) hanya untuk mengingat
  pilihan saat toggle dinyalakan lagi; sumber kebenaran aktif = store.
- Isolasi save: sebelum Main dengan Free Battle ON + isolasi ON,
  panggil `store.backupSave()` (false = belum ada save, lanjut saja;
  IOException "backup sudah ada" = tanya pengguna: pulihkan dulu atau
  buang backup — jangan diam-diam menimpa). Saat kembali ke launcher
  dan `store.hasSaveBackup()`: tawarkan dialog "Pulihkan save sebelum
  Free Battle? Progres sejak itu (termasuk di luar Free Battle) akan
  dibuang." [Pulihkan = restoreSave()] [Simpan progres = discardSaveBackup()].
- Peringatan wajib di UI (isolasi OFF): "Menyelesaikan Free Battle
  tetap tercatat sebagai misi Girl's Heart karakter itu (clear, rank,
  zeni, exp, unlock). Nyalakan Isolasi save kalau tidak mau tercatat."

## Batasan jujur (jangan dijanjikan lebih)

- Belum dites di HP: boss/stage hasil patch belum terlihat in-game.
  Risiko sisa: AI/costume musuh mengikuti record placement (id saja yang
  diganti; level musuh dari unit misi tetap bawaan arena), spawn point
  boss bawaan arena, dan stage lain bisa saja punya batas arena/trigger
  yang tidak cocok dengan placement misi ini (zako spawn di koordinat
  stage asal). Stage bg12 (dipakai pair/special) contoh paling aman
  untuk tes pertama.
- Hanya 25 karakter base; Daidoji/Rin/Sayuri/DLC tidak ditawarkan
  (data base menandai grup 25+ level -1 / placeholder).
- Satu boss saja, tanpa zako custom, tanpa ganti wave/cerita/ADV:
  dialog Girl's Heart misi itu tetap muncul.
- Reward tidak bisa dimatikan per se (tidak ada hook reward terbukti
  aman); isolasi save adalah satu-satunya pemisah, dan ia membuang
  seluruh progres sesi.
- Kalau update/DLC terpasang mengubah arcade/placement, ekstraksi
  mengambil dari 00-update lebih dulu; guard format menolak data yang
  tidak cocok daripada mempatch membabi buta.

## Protokol tes HP

1. Free Battle ON, Karakter Ikaruga, Musuh Miyabi, Stage bg12,
   Isolasi save ON -> Main -> Girl's Heart Ikaruga misi 1:
   boss harus Miyabi, stage harus bg12 (bukan stage asli misi itu),
   log sesi memuat baris `repatch chunk: ... 005-freebattle ...` di atas
   + `overlaying ... first read` untuk kedua file. Upload log.
2. Selesaikan/kalah, keluar ke launcher: dialog pulihkan save muncul;
   pulihkan -> progres Girl's Heart Ikaruga tidak berubah.
3. Matikan Free Battle -> Main -> misi yang sama kembali boss/stage asli.
4. Regresi: mod pengguna lain tetap jalan; Free Battle menang atas mod
   yang menyentuh file yang sama (prioritas 005 < 010).

## Preload Free Battle + save slot (2026-12-20)

Menu launcher: MAIN, **FREE BATTLE** tepat di bawahnya, lalu
GRAFIK..SISTEM. Ketuk FREE BATTLE langsung start game: panel
Free Battle **native** tampil sejak frame pertama (pemain/musuh
avatar, tempat, full max, Practice/AI, slot save, Mulai/Kembali)
sambil boot jalan di belakang backdrop opak panel — guest tidak
dipause, input asli di-shield, logo/movie/title tidak terlihat
bocor. MAIN biasa tetap manual tanpa panel/cover. Pintu
Nirkabel tetap membuka panel native yang sama; exit
menang/kalah/pause-abort tetap menu Nirkabel asli.

Slot save: default slot terbaru dari launcher
(`senran_freebattle_save_slot` -> env
`RECOMP_SENRAN_FREEBATTLE_SAVE_SLOT`), bisa diganti di panel
native sampai Mulai. **Continue ditahan sampai Mulai** (title
state9/4: nol tulis choice, nol pulse Cross, dialog load tidak
dijawab) karena dialog load bisa datang sebelum selesai
memilih — apalagi skip logo/timer mempercepat boot — dan load
terverifikasi tidak bisa dibatalkan. Jadi perubahan slot
sebelum Mulai selalu berlaku; sesudah Mulai cover singkat
menampilkan slot yang dimuat, dialog load hanya menjawab baris
exists slot terpilih + Yes slot itu (overwrite/save/delete
tidak pernah, slot absen/tanpa save/dialog bukan-load/timeout
75 dtk **dari Mulai** = tombol Lanjut manual). Scene12 Dojo
siap: apply overlay + counter tepat sekali, langsung Homura
misi1. Kostum/aksesori/rambut dressing room dari save slot
terpilih yang dimuat game ikut; tidak ada restore/prompt
backup, save tidak di-overwrite/delete oleh jalur ini.

Kembali di panel preload (tombol/Back/Escape) = tutup game ke
launcher tanpa start battle, tanpa bocor ke title/Dojo manual,
save tidak disentuh. Log bukti: `freebattle preload: ketuk
launcher ... panel-native-sejak-awal ...`, `slot save dipilih
... Continue masih ditahan`, `Mulai ... Continue dilepas`,
`scene12 Dojo siap apply-overlay-sekali + counter=...`, plus
`freebattle save-source: preload-panel/preload-mulai ...`.

Batas jujur: preload/Continue-ditahan baru terbukti lokal (tes
sesi + slot scan ASan/UBSan, compile overlay.cpp + Java),
belum tes HP; lama Mulai->battle sesudah panel (Continue +
load + Dojo) perlu log HP, kostum musuh CPU mengikuti spawn
game dan perlu bukti visual.
