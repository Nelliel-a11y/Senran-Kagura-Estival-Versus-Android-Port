# Senran Kagura: Estival Versus — Android Port

Port native Android untuk **Senran Kagura: Estival Versus (US, PCSE00787, base v1.00)**
berbasis static recompilation [Project Nativ / nativ-SP](https://github.com/Luufen/nativ-SP).
Ini **bukan emulator**: kode game dikompilasi ulang menjadi ARM64 native, bukan
dijalankan lewat emulasi CPU/JIT seperti Vita3K.

**Versi GitHub: v1.0** · package `com.senran.ev` · versionCode 1
(basis internal importer188; stamp log tetap `importer188 vc190` supaya log
lama dan baru bisa dibedakan).

> **APK ini tidak berisi data game.** Kamu harus mengimpor sendiri
> **PKG + `work.bin`** dari salinan game milikmu di dalam aplikasi.
> Update/DLC/save juga diimpor sendiri sebagai ZIP. Jangan sebarkan
> data game, `work.bin`, keystore, atau kredensial apa pun.

## Fitur

- **Importer khusus satu game** — impor PKG + `work.bin` sendiri, tanpa
  firmware/setup emulator umum, tanpa data game tertanam.
- **Grafik** — render 1×/1,5×/2×, mode Penuh/Pintar, Render 3D 0,75×/0,5×,
  Hor+ layar penuh tanpa crop/squash (default Asli 16:9, movie 16:9 FIT),
  efek/bayangan bisa diatur, FXAA, Smart Enhance/Post, preset
  Lowest–Maksimal (Maksimal tidak memotong apa pun).
- **Performa** — Native 45/60 FPS, frame generation, penempatan thread
  Dinamis/Normal/audio stabil, cache mapped, driver sistem atau driver
  Vulkan custom (MaliSX/PanVK/Turnip) lewat impor manual, HUD
  CPU/GPU/FPS/RAM/suhu yang bisa digeser.
- **Kontrol** — mode Emulator/Macro/Mobile, tombol geser/resize/opacity,
  macro dengan label dan delay yang bisa diedit, kamera geser layar penuh,
  deadzone/sensitivitas, touchscreen Vita untuk menu, layout tersimpan.
- **Bahasa Indonesia** — patch ID/EN untuk menu/dialog/tutorial/subtitle/
  teks gambar (tulisan Jepang dan combo hit tetap asli; label stat
  Attack/Defense/Mastery/Luck tetap Inggris). Kredit SYSTEM: Naliylul.
- **MODS** — impor ZIP, on/off dan prioritas global, kelompok
  Umum/Karakter/Kostum/Lainnya dan per karakter, reload tanpa tutup game,
  mod delta kecil.
- **Update/DLC** — impor ZIP, overlay patch per-entri dengan toggle dan
  rollback. Kostum DLC patch-only belum tampil (dalam pengerjaan bertahap).
- **Cheat** — HP/SP/Zeni dan impor file `.psv`.
- **Free Battle** — masuk lewat Nirkabel di dalam game, pilih
  pemain/musuh/tempat dengan avatar, AI lima mode
  (Diam/Pasif/Normal/Agresif/Maks), level 50, dialog misi dihilangkan,
  menang/kalah/batal langsung kembali ke menu Nirkabel asli, termasuk
  Sayuri di roster.
- **Save & log** — memakai save paling baru yang loadable; menu
  **Kirim log** (Ya/Tidak). Endpoint upload log di source ini kosong
  (placeholder), jadi log dikirim manual/SAF sampai kamu mengisi
  endpoint milikmu sendiri di `LogUpload.java`.

## Kelebihan dibanding emulator (Vita3K)

- Native ARM64, bukan emulasi CPU/JIT Vita — overhead jauh lebih kecil.
- FPS bisa dibuka: Native 45/60 dan framegen (di HP pengembang, Vita3K
  combat 2× kebanyakan 28–31 FPS).
- Hor+ layar penuh tanpa crop/squash, pengaturan render/efek/bayangan.
- Kontrol mobile khusus: Macro/Mobile, tombol geser, kamera layar, HUD.
- Bahasa Indonesia, MODS on/off/prioritas, Free Battle, cheat, dan
  overlay patch langsung di dalam APK.
- Importer khusus satu game, tanpa firmware dan setup emulator umum.

Catatan jujur: di HP lemah (mis. Unisoc T612/Helio G85) Vita3K masih bisa
lebih stabil di 30 FPS 1×. Keunggulan port ini paling terasa di HP kelas
Unisoc T820 dan fitur khususnya; bukan otomatis lebih ringan di semua HP.
v1.0 belum terverifikasi penuh di HP — hasil tes perangkat yang menentukan.

## Install

1. Install APK v1.0 (package `com.senran.ev`). Karena nama paket baru,
   APK ini **tidak menimpa** build internal lama dan data/import/save lama
   **tidak otomatis pindah** — impor ulang PKG + `work.bin` milikmu.
2. Buka aplikasi, impor PKG + `work.bin`, lalu MAIN.
3. Opsional: impor update/DLC/save dan mod lewat menu di aplikasi.

## Source

- `nativ-SP/` — runtime/recompiler hasil modifikasi nativ-SP
  (commit upstream `93bf363`) termasuk pack `packs/PCSE00787`.
- `android-importer/` — launcher/importer Android dan `build_apk.py`.
- Aset PNG runtime disimpan sebagai `.png.b64` (snapshot teks); jalankan
  `python3 tools/restore_binary_assets.py` untuk mengembalikannya.
- Yang **tidak** ada di repo: data game, `work.bin`, patch bahasa
  Indonesia (`id-patch/package`), aset media launcher, keystore,
  endpoint log privat, log, APK, dan mod berlisensi. Build lokal
  membutuhkan file-file privat itu di tempatnya (lihat `.gitignore`)
  dan `SENRAN_KEYSTORE_PASS` untuk password keystore milikmu.

## Lisensi

GPL-2.0-or-later (lihat `LICENSE` dan `THIRD_PARTY.md`), mengikuti
Project Nativ / nativ-SP. Senran Kagura adalah merek dagang pemiliknya;
proyek ini tidak berafiliasi dengan Marvelous/XSEED.

---

# English

Native Android port of **Senran Kagura: Estival Versus (US, PCSE00787,
base v1.00)** built on [Project Nativ / nativ-SP](https://github.com/Luufen/nativ-SP)
static recompilation. This is **not an emulator**: the game code is
recompiled to native ARM64 instead of running through CPU/JIT emulation
like Vita3K.

**GitHub version: v1.0** · package `com.senran.ev` · versionCode 1
(internal basis importer188; the log stamp stays `importer188 vc190`).

> **This APK contains no game data.** You must import your own
> **PKG + `work.bin`** from your own copy of the game inside the app.
> Update/DLC/saves are imported separately as ZIP files. Do not share
> game data, `work.bin`, keystores, or any credentials.

## Features

- Dedicated single-game importer (your own PKG + `work.bin`, no firmware,
  no embedded game data).
- Graphics: 1×/1.5×/2× render, Full/Smart modes, 0.75×/0.5× 3D render,
  Hor+ fullscreen without crop/squash (default original 16:9, movies
  16:9 FIT), effects/shadows, FXAA, Smart Enhance/Post, Lowest–Maximum
  presets (Maximum cuts nothing).
- Performance: Native 45/60 FPS, frame generation, Dynamic/Normal/stable
  audio thread placement, mapped cache, system or custom Vulkan driver
  import (MaliSX/PanVK/Turnip), movable CPU/GPU/FPS/RAM/temperature HUD.
- Controls: Emulator/Macro/Mobile modes, draggable/resizable buttons with
  opacity, editable macros with delay, full-screen camera swipe,
  deadzone/sensitivity, Vita touchscreen menus, saved layouts.
- Indonesian language patch (ID/EN) for menus/dialogue/tutorials/
  subtitles/image text.
- MODS: ZIP import, on/off with global priority, grouped
  General/Character/Costume/Other and per character, live reload,
  small delta mods.
- Update/DLC ZIP import with per-entry patch overlay, toggle and rollback
  (patch-only DLC costumes not shown yet).
- Cheats: HP/SP/Zeni and `.psv` import.
- Free Battle via the in-game Wireless menu: pick player/enemy/place with
  avatars, five AI modes, level 50, mission dialogue removed, exit
  straight back to the original Wireless menu, Sayuri included.
- Newest loadable save is used; **Send log** menu (Yes/No). The log-upload
  endpoint in this source is an empty placeholder, so logs are sent
  manually/via SAF until you fill in your own endpoint in `LogUpload.java`.

## Advantages over an emulator (Vita3K)

Native ARM64 instead of Vita CPU/JIT emulation; unlockable Native 45/60
FPS and frame generation; Hor+ fullscreen without crop/squash; dedicated
mobile controls and HUD; Indonesian patch, MODS, Free Battle, cheats and
patch overlay inside the APK; a single-game importer with no firmware or
general emulator setup. Honest caveat: on weaker phones (e.g. Unisoc
T612/Helio G85) Vita3K can still be steadier at 30 FPS 1×; this port
shines on Unisoc T820-class hardware and its dedicated features. v1.0 is
not yet fully verified on a phone.

## Install

Install the v1.0 APK (`com.senran.ev`). The new package name means it does
**not** overwrite older internal builds and old data/imports/saves do
**not** carry over automatically — re-import your own PKG + `work.bin`.

## Source & license

`nativ-SP/` is the modified runtime/recompiler (upstream commit
`93bf363`) including the `packs/PCSE00787` pack; `android-importer/` is
the Android launcher/importer. Runtime PNG assets are stored as
`.png.b64`; run `python3 tools/restore_binary_assets.py` to restore them.
Not in this repo: game data, `work.bin`, the Indonesian patch package,
launcher media assets, keystores, private log endpoints, logs, APKs, or
licensed mods. Local builds need those private files in place (see
`.gitignore`) and `SENRAN_KEYSTORE_PASS` for your keystore password.

GPL-2.0-or-later (see `LICENSE` and `THIRD_PARTY.md`), following Project
Nativ / nativ-SP. Senran Kagura is a trademark of its owners; this
project is not affiliated with Marvelous/XSEED.
