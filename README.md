# Senran Kagura: Estival Versus — Android Port

Port native Android untuk **Senran Kagura: Estival Versus (US, PCSE00787)**,
berbasis static recompilation Project Nativ / nativ-SP. Bukan emulator.

**Versi GitHub v1.1** · build internal **vc252** (`importer196-test`,
versionCode 252). Build ini menjalankan **eboot update 1.21 secara native**;
penamaan GitHub disederhanakan jadi v1.1, vc252 tetap identitas internal
untuk log/fallback.

> APK tidak berisi data game. Impor sendiri **PKG + `work.bin`** dari
> salinan game milikmu. **Update v1.21 wajib terpasang dan ON**; DLC/save
> diimpor sendiri sebagai ZIP. Base 1.00 saja tetap pakai v1.0 (vc245).
> Lihat `PATCH_NOTES-v1.1.md`.

## Install

1. Install APK v1.1 menimpa build sebelumnya, jangan uninstall.
2. Buka aplikasi, impor PKG + `work.bin`, impor update v1.21, lalu MAIN.
3. Opsional: impor DLC/save dan mod dari menu aplikasi.

## Fitur inti

- Render 1×/1,5×/2× (sampai 6×), Hor+ tanpa crop/squash,
  Native 45/60/90/120, framegen, driver sistem/custom, HUD performa.
- Kontrol Emulator/Macro/Mobile, tombol geser, kamera layar penuh.
- Bahasa Indonesia ID/EN.
- MODS ZIP on/off/prioritas, kelompok Umum/Karakter/Kostum/Lainnya.
- DLC native 1.21, cheat HP/SP/Zeni.
- Free Battle lewat Nirkabel: pilih pemain/musuh/tempat, tanpa dialog misi.
- Compile shader di awal, PGO-use.

## Status

Gain PGO dan fix animasi UI v1.1 belum phone-proven penuh. Bug yang masih
ada dicatat di `PATCH_NOTES-v1.1.md`.
Source: `nativ-SP/` + `android-importer/`.
Data game, `work.bin`, keystore, dan mod berlisensi tidak ada di repo.
Lisensi GPL-2.0-or-later (`LICENSE`, `THIRD_PARTY.md`).
