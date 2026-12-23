# Senran Kagura: Estival Versus — Android Port

Port native Android untuk **Senran Kagura: Estival Versus (US, PCSE00787, base v1.00)**,
berbasis static recompilation Project Nativ / nativ-SP. Bukan emulator.

**Versi GitHub v1.0** · build internal **vc245** (`importer196-test`,
versionCode 245, stamp log `vc245+daleman-gate-...`). Penamaan GitHub
disederhanakan jadi v1.0; vc245 tetap identitas internal untuk log/fallback.

> APK tidak berisi data game. Impor sendiri **PKG + `work.bin`** dari
> salinan game milikmu. Update/DLC/save diimpor sendiri sebagai ZIP.
> APK v1.0 (internal vc245) belum terpasang sebagai GitHub Release asset;
> lihat `PATCH_NOTES-v1.0.md`.

## Install

1. Install APK v1.0 menimpa build sebelumnya, jangan uninstall.
2. Buka aplikasi, impor PKG + `work.bin`, lalu MAIN.
3. Opsional: impor update/DLC/save dan mod dari menu aplikasi.

## Fitur inti

- Render 1×/1,5×/2×, Hor+ tanpa crop/squash, Native 45/60/90/120,
  framegen, driver sistem/custom, HUD performa.
- Kontrol Emulator/Macro/Mobile, tombol geser, kamera layar penuh.
- Bahasa Indonesia ID/EN.
- MODS ZIP on/off/prioritas, kelompok Umum/Karakter/Kostum/Lainnya.
- Update/DLC overlay per-entri, cheat HP/SP/Zeni.
- Free Battle lewat Nirkabel: pilih pemain/musuh/tempat, tanpa dialog misi.

## Status

Belum phone-proven untuk fix vc243–vc245. Bug belum difix (DLC,
Ayame/Naraku/True Kagura langsung transformasi, misi DLC, popup,
stuck loading jarang/random, online) dicatat di `PATCH_NOTES-v1.0.md`.
Source: `nativ-SP/` + `android-importer/`.
Data game, `work.bin`, keystore, dan mod berlisensi tidak ada di repo.
Lisensi GPL-2.0-or-later (`LICENSE`, `THIRD_PARTY.md`).
