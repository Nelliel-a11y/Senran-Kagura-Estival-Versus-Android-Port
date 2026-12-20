# v122 — MODS on/off in-game + pilihan badan Miyabi/Ikaruga

Kontrak untuk mod sibling (v0.9.8): TIDAK ada field mod.json baru yang wajib.
Mod tetap membawa CAT Miyabi + `context_overlay.dressing_room` seperti
v0.9.7 (Uniform/FreeCos H+L -> "original"). APK yang menggeneralisasi:

- Mod yang punya aturan dressing_room apa pun = "ruled mod". Hanya entri
  ruled mod yang kena pilihan badan; mod lain tidak berubah.
- Klasifikasi dari internal path entri ruled mod:
  - Normal  = `Model/Costume/Uniform/*` + `Model/Costume/FreeCos/*`
  - Transform = `Model/Costume/Ninja/*`
  - Weapon (`/wpn<digit>`), face/hair (pl01/hr01), UI: selalu byte mod
    di gameplay (kepala+senjata Miyabi), kecuali dressing (di bawah).
- Pilihan persisten (settings.ini file game, own keys):
  - `miyabi_body_normal`    0=Ikaruga (DEFAULT) 1=Miyabi
  - `miyabi_body_transform` 0=Ikaruga 1=Miyabi (DEFAULT)
  Kombinasi: default Normal Ikaruga+Transform Miyabi; full Ikaruga
  (0,0); full Miyabi (1,1); normal-only Miyabi (1,0);
  transform-only Miyabi = default (0,1).
- "Ikaruga" = byte entri ASLI game disajikan di slot entri mod
  (orig_off/orig_size, padding nol sampai ukuran mod), mekanisme yang
  sama dengan dressing v120/v121. Offset/ukuran yang dilihat game tidak
  pernah berubah, jadi tabel ChunkXX.bin yang sudah di-cache game tetap
  sah dan pilihan berlaku pada load misi berikutnya (entri dibaca ulang),
  tanpa Main ulang. Model yang sudah ter-cache game tidak berubah
  sampai dibaca ulang.
- Dressing room tetap v121 apa pun pilihan badan: semua entri
  Model/Costume/ + weapon ruled mod = original, face/hair = mod
  (fix crash dressing; Ninja di dressing tetap Ikaruga).

## MODS on/off in-game

- Toggle di Game > MODS menulis/menghapus `<fs>/repatch/<mod>.off`
  (persis penanda launcher; launcher membaca keadaan yang sama).
- Supaya nyala/mati aman di tengah run, peta entri Chunk sekarang
  dibangun untuk SEMUA mod terpasang (nyala+mati) sejak awal: slot
  entri (offset virtual + ukuran) ditentukan kandidat prioritas
  tertinggi apa pun keadaannya, tabel bin dipatch sekali. Saat entri
  dibaca, kandidat prioritas tertinggi yang sedang NYALA disajikan
  (file-nya harus muat di slot; lebih besar dari slot = dilewati ke
  kandidat berikut/original, tidak pernah dipotong); tidak ada yang
  nyala = byte original di-padding ke slot. Jadi mematikan mod
  Miyabi in-game = badan+senjata+kepala kembali Ikaruga pada load
  berikutnya, menyalakan lagi = Miyabi lagi, tanpa offset bergeser.
- File utuh (whole-file overlay) juga memeriksa `.off` pada tiap open,
  jadi toggle berlaku pada open berikutnya.
- Batasan jujur: (1) mod yang BARU diimpor saat game jalan tidak ada di
  peta awal -> perlu Main berikutnya (impor tetap di launcher);
  prioritas/hapus juga tetap launcher + Main berikutnya.
  (2) Mod mati sejak start tetap menempati slot virtualnya: game
  melihat ukuran entri mod dengan byte original ber-padding (sama
  seperti dressing v121) — belum terbukti di HP untuk gameplay.
  (3) filename.bin/ChunkXX.bin/.tpk file-utuh dari mod yang ditoggle
  bisa membuat peta entri basi sampai Main berikutnya.
  (4) 00-update tidak ditoggle in-game (tetap SISTEM launcher).
- Kill switch lama tetap: RECOMP_REPATCH=0 = tanpa mod;
  RECOMP_CONTEXT_OVERLAY=0 = tanpa konteks dressing DAN tanpa pilihan
  badan (perilaku v119).

## Bukti log (Upload log)

- build: `repatch: mod i/n "X" on|off (v122 live toggle...)`
- build: `repatch body: normal=Ikaruga|Miyabi transform=... classified
  normal N transform M entries (ruled mods only)`
- toggle UI: `mods ui: "X" -> ON|OFF (.off written|removed; applies at
  next mission load / file re-read)`
- pilihan badan UI: `mods ui: body normal=Ikaruga transform=Miyabi
  (saved; applies at next mission load)`
- aktivasi saat entri dibaca (perubahan keputusan per entri):
  `repatch serve: Model/Costume/Uniform/01_00_H.cat <- original
  (body normal=Ikaruga) seq=...` / `<- mod "010-..." (body
  transform=Miyabi)` / `<- original (mod off / no enabled candidate)` /
  dressing tetap `repatch context: dressing_room serving original ...`.

## v158 — baris badan Kurumi (pl19/Ryona) terpisah dari Miyabi

Sebelum v158 semua ruled mod berbagi baris Miyabi, jadi mod Kurumi
menggantikan Ryona (pl19, `context_overlay` Uniform/18_00 H+L ->
original) mengikuti `miyabi_body_*` dengan label Ikaruga/Miyabi.
Sekarang:

- Deteksi di repatch: ruled mod yang path kandidatnya membawa sinyal
  pl19 (segmen `pl19`/`wpn19`/`hr19` atau `Model/Costume/Ninja/19_`)
  adalah mod badan Kurumi. Uniform/18_ saja bukan sinyal (slot bersama
  Ryobi); Uniform18 Kurumi diklaim lewat sinyal pl19 mod yang sama.
  NN kostum Uniform/Ninja menimpa pemilik mod (01=Miyabi, 19=Kurumi)
  supaya pack gabungan pl01+pl19 tetap per karakter; FreeCos mengikuti
  pemilik mod (NN-nya id kostum).
- Pilihan persisten terpisah (settings.ini file game, own keys):
  - `kurumi_body_normal`    0=Ryona 1=Kurumi (DEFAULT)
  - `kurumi_body_transform` 0=Ryona 1=Kurumi (DEFAULT)
  Default Kurumi penuh. "Ryona" = byte asli di slot mod, kepala/
  senjata/motion/voice tetap Kurumi. Dressing tetap original
  costume+weapon apa pun pilihan, sama seperti Miyabi.
- UI: grup Ryona selalu ada (launcher MODS + Game > MODS in-game,
  seperti Ikaruga) dengan baris "Mod Kurumi: badan Normal/Transform"
  pilihan Ryona/Kurumi (ID/EN). Baris Miyabi di grup Ikaruga tidak
  berubah (default Normal Ikaruga, Transform Miyabi).
- Bukti log: `repatch body kurumi: mod "..." is a pl19/Kurumi ruled
  body mod`, `repatch body kurumi: normal=Kurumi transform=Kurumi
  classified normal N transform N`, serve `kurumi body normal=Kurumi`
  / `kurumi body normal=Ryona`, dan `mods ui: kurumi body normal=...
  transform=...` saat baris in-game diubah.
- Tes host: `nativ-SP/runtime/tests/kurumi_body_test.c` (mod Miyabi +
  Kurumi bersamaan: default, Kurumi saja diubah, Miyabi saja diubah,
  dressing, exit) 28/28 lolos.
