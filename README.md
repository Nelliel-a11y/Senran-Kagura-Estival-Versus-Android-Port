# Senran Kagura: Estival Versus — Android Port

Port native Android untuk **Senran Kagura: Estival Versus (US, PCSE00787, base v1.00)**,
berbasis static recompilation Project Nativ / nativ-SP. Bukan emulator.

**v1.0** · package `com.senran.ev` · versionCode 1 · basis internal importer188
(stamp log `importer188 vc190`).

> APK tidak berisi data game. Impor sendiri **PKG + `work.bin`** dari
> salinan game milikmu. Update/DLC/save diimpor sendiri sebagai ZIP.

## Install

1. Install APK v1.0. Package baru: tidak menimpa build lama, data lama
   tidak otomatis pindah.
2. Buka aplikasi, impor PKG + `work.bin`, lalu MAIN.
3. Opsional: impor update/DLC/save dan mod dari menu aplikasi.

## Fitur inti

- Render 1×/1,5×/2×, Hor+ tanpa crop/squash, Native 45/60, framegen,
  driver sistem/custom, HUD performa.
- Kontrol Emulator/Macro/Mobile, tombol geser, kamera layar penuh.
- Bahasa Indonesia ID/EN.
- MODS ZIP on/off/prioritas, kelompok Umum/Karakter/Kostum/Lainnya.
- Update/DLC overlay per-entri, cheat HP/SP/Zeni + impor `.psv`.
- Free Battle lewat Nirkabel: pilih pemain/musuh/tempat, AI lima mode,
  level 50, tanpa dialog misi.

## Status

Belum terverifikasi penuh di HP. Kostum DLC patch-only belum tampil.
Endpoint Kirim log kosong (placeholder) — log dikirim manual/SAF.
Source: `nativ-SP/` + `android-importer/`; aset PNG/FSR disimpan
`.b64`, pulihkan dengan `python3 tools/restore_binary_assets.py`.
Data game, `work.bin`, keystore, dan mod berlisensi tidak ada di repo.
Lisensi GPL-2.0-or-later (`LICENSE`, `THIRD_PARTY.md`).
