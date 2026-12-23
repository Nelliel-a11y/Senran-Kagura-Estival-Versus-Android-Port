# Senran Kagura: Estival Versus — Android Port v1.0

Versi GitHub **v1.0** = build internal **vc245** (`importer196-test`, versionCode 245). Penamaan GitHub dibedakan dari build tes Drive; vc245 tetap dicatat sebagai identitas internal/log.

APK: `importer196-test-vc245.apk`, 32.873.538 byte,
MD5 `080fb7a99aa2028fa780b88b96743a4f`,
SHA-256 `63f5e7ad1ddac81ff5efa544c4f42507e86a22c4ea51e7c90eb5711d49cbcf2c`.
Install menimpa versi sebelumnya, jangan uninstall. Fallback vc244/v196.
Tidak berisi data game: impor sendiri PKG + `work.bin` dari salinan milikmu.

> **Belum phone-proven.** Fix daleman vc245, white-screen vc243, dan
> Native 90 vc244 baru terbukti di simulasi/logika lokal, belum di HP.

## Yang baru

- **vc245 — gate daleman Yoruichi saja.** Dummy Bura/Swim dari mod
  Yoruichi hanya menang untuk Ryofu/Yoruichi; Ayane, Sonsaku, Kan'u,
  dan karakter base style6 kembali memakai daleman asli. Toggle Ryofu
  original tetap asli. Paket mod yang wajib dipakai adalah Yoruichi
  jari ACT lama yang masih ber-dummy, bukan paket tanpa-dummy.
- **vc244 — Native 90 tidak lagi terkunci 60.** Grid vblank mengikuti
  90 Hz seperti 120 Hz; Native 45 tetap grid 60.
- **vc243 — white screen setelah Free Battle.** Flag akhir `0x80000`
  dipasang sejak Mulai tiap generasi dan dibersihkan di akhir sesi,
  menutup jendela timing KO yang terlewat di HP lambat.
- **vc242 — PGO-use.** Profil hasil rekaman vc241 dipakai compiler;
  fitur rekam PGO sudah dihapus, APK tidak merekam lagi. Sesi G85/T820
  menunjukkan peningkatan, tapi atribusi murni PGO belum terisolasi.
- **vc240/vc239 — ADPF produsen + Bsymbolic.** Sesi ADPF ditolak OEM
  di T820 Nelliel sehingga tidak bisa engage di HP itu; Bsymbolic
  terpasang tanpa regresi teratribusi, gain belum terbukti.
- **vc237 — timer per-draw tidak lagi nyala diam-diam** gara-gara
  HUD/perflog. HUD performa OFF wajib untuk perbandingan CPU bersih.
- **Free Battle 3 generasi** win/KO terbukti aman di vc240, panel
  tidak auto-open setelah keluar ke Nirkabel.

## Bug yang belum difix

- DLC: `canbadge00–37` belum ada jalur equip; sebagian aksesori belum
  terbukti; gate Swim/Bura terpisah.
- Ayame, Naraku, dan True Kagura masih langsung masuk mode
  transformasi/Ninja saat spawn; Frantic Ayame belum bisa dipakai.
- Misi DLC belum jalan (CE0002 ditolak, CE0004 stuck loading).
- Popup "Koneksi terputus" setelah Free Battle masih muncul
  (tidak force-close).
- White screen dan Native 90: fix vc243/vc244 belum phone-proven.
- ADPF: sesi hint ditolak OEM T820, tidak ada gain di HP itu.
- Performa: scene ramai render 2x Effects Penuh masih GPU-bound di
  T820; Native 60 stabil belum tercapai tanpa menurunkan visual.
- Stuck loading setelah stage: jarang banget dan random, belum ada
  fix yang terbukti. Tunggu ±60 detik lalu Kirim log.
- Online belum ada (ditunda).
