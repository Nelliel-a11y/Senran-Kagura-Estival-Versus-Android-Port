# Senran Kagura: Estival Versus — Android Port v1.1 (internal vc252)

Versi GitHub **v1.1**, build internal **vc252** (`importer196-test`,
versionCode 252, versionName `1.21-importer196-test`, label `(TES 1.21)`).
APK: `importer196-test-vc252.apk`, 35.884.098 byte,
MD5 `8baacf47aa8f6f7ca6b7b3201ea8ce08`,
SHA-256 `5011f230c0936f796c0822a9dad50f20cee0b009972fb59d4aaf7d3f3cd17078`.

APK tidak berisi data game. Impor sendiri PKG + `work.bin` dari salinan
milikmu, lalu impor update v1.21 dan DLC sebagai ZIP.

> **Update v1.21 wajib terpasang dan ON.** Build ini menjalankan eboot
> 1.21 secara native; tanpa update game akan force-close. Base 1.00 saja
> tetap pakai v1.0 (internal vc245). Install menimpa versi sebelumnya,
> jangan uninstall.

## Yang baru dari v1.0 (vc245)

- **Eboot 1.21 native.** Game sekarang direcompile dari eboot update
  1.21 langsung, bukan lagi eboot 1.00 + data update sebagai overlay.
  Title menampilkan Ver 1.21 asli, dan DLC/misi/karakter DLC berjalan
  lewat kode game sendiri seperti di Vita3K.
- **Semua fitur vc251 diremap ke 1.21**: Free Battle custom, Hor+
  tanpa gepeng, Native 45/60/90/120 + framegen, cheat HP/SP/Zeni,
  patch Bahasa Indonesia, mod loader, compile shader di awal,
  pacing rata anti-jedug, dan optimasi performa sebelumnya.
- **DLC terbaca native**: karakter dan kostum DLC tidak lagi
  "Unpurchased", avatar Sonsaku/Ryofu/Kan'u tampil, nama mereka benar
  (bukan Sun Ce/Lu Bu/Guan Yu).
- **Cheat HP/SP/Zeni berfungsi lagi** di 1.21, hanya untuk pemain
  (musuh/mirror tidak ikut).
- **Fix kecepatan animasi UI**: animasi menu/loading/tips tidak lagi
  2x–4x lebih cepat di Native 60/90/120.
- **PGO-use 1.21**: profil PGO direkam ulang di T820 untuk binary
  1.21 dan dipakai build ini. Gain-nya belum terukur A/B.
- **Compile shader di awal** default ON untuk install baru (pilihan
  tersimpan dihormati), bisa dibatalkan dari kartu compile; cache
  pipeline diperbesar supaya hasil compile tidak terbuang.

## Belum terbukti / bug yang masih ada

- Gain PGO dan fix animasi UI belum phone-proven penuh.
- Daleman Kagura (Swim 00_23) belum terkonfirmasi di HP.
- Misi DLC Pair/Special, reward/clear/save persistence belum terbukti
  penuh di jalur native 1.21.
- Popup "Koneksi terputus" setelah Free Battle masih bisa muncul
  (tidak force-close).
- Stuck loading setelah stage: jarang dan random, belum ada fix
  terbukti. Tunggu ±60 detik lalu Kirim log.
- Performa scene ramai render 2x masih GPU-bound di T820; Native 60
  stabil belum tercapai tanpa menurunkan visual.
- Online belum ada (ditunda).

## Cara install

1. Download `importer196-test-vc252.apk` dari release ini.
2. Install menimpa versi sebelumnya, **jangan uninstall**, force-stop
   aplikasi sekali.
3. Impor PKG + `work.bin`, lalu impor update v1.21 (wajib, ON) dan
   DLC bila punya.
4. MAIN.

Fallback: v1.0 (internal vc245). Kalau Android menolak downgrade,
jangan uninstall — laporkan dulu.
