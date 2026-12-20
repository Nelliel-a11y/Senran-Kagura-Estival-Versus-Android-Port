# Sinkron setting launcher <-> in-game (v47, backend)

Backend: `src/org/projectnativ/app/SettingsStore.java` (file baru; `build_apk.py`
mengambil semua `*.java` di `src/.../app`, jadi tidak perlu ubah build).
`SetupActivity.java` TIDAK diubah oleh pekerjaan ini; integrasi UI + env oleh
koordinator mengikuti dokumen ini.

## Di mana setting in-game disimpan

Dua file teks `key = value` (runtime/core/settings.c, main.c):

| Layer | Path di HP | Isi |
|---|---|---|
| Game | `<getExternalFilesDir(null)>/settings.ini` (cwd game, `NATIV_DATA`; fallback `getFilesDir()`) | key khusus game (`fov, view_distance, scenery_detail, character_detail, private_server, net_redirect, skip_mission_intros, menu_hint_shown, controller_layout, cheats_on`) + override per-game + identitas (`np_*`, `open_psid` bisa di sini) |
| Shared | `<getFilesDir()>/settings.ini` | semua key lain. Runtime memanggil `SDL_GetPrefPath("ProjectNativ","Nativ")`, tetapi SDL Android mengabaikan org/app dan mengembalikan `getFilesDir()+"/"` — **bukan** subfolder `ProjectNativ/Nativ` |

Aturan runtime yang ditiru `SettingsStore`:

- Baca: file game > file shared > default konsumen. Env `RECOMP_*` tertentu
  menang atas keduanya (tabel env di bawah).
- Tulis key shared: ke file shared **dan override game-nya dihapus**. Tulis key
  game: ke file game.
- Save runtime merge dengan isi disk + atomik `.tmp`+rename, tetapi membuang
  komentar dan memotong 200 baris/layer (`MAXLINE`). Key maks 31 char, value
  maks 95 char. `SettingsStore` mempertahankan komentar/urutan/key tak dikenal.
- Nilai kosong `key = ` tetap dihitung ADA (`settings_has`), beda dari baris
  dihapus. Reset `SettingsStore` menghapus baris; konsumen sama kecuali `has()`.
- Runtime membaca kedua file **sekali di `main()`**, tidak pernah membaca ulang.

## Launcher saat ini menulis apa

`SetupActivity` -> SharedPreferences `senran` (proses utama), diteruskan sebagai
Intent extra ke `NativActivity` (proses `:game`) yang menyetel env sebelum SDL:

| Pref `senran/*` | Nilai | Env di NativActivity | Key ini terkait |
|---|---|---|---|
| `preset` | seimbang/performa/maksimal/vita3k | bundel env (lihat bawah) | tidak ada key-nya |
| `render` | 1x/1_5x/2x_penuh/2x_pintar | `RECOMP_RENDER_SCALE` + `RECOMP_MIXED_2D` selalu | `render_scale`, `render_scale_mode` |
| `hud` | bool, default true | `RECOMP_OSD` + `RECOMP_HUD_GAMEHUB` selalu | `hud_display`, `osd` (tersimpan menang) |
| `shadow` | asli/lembut | `RECOMP_SHADOW_FILTER` 0/1 selalu | `shadow_filter` |
| `aspect` | asli/fullscreen | `RECOMP_ASPECT=window` hanya fullscreen | `aspect_ratio` |
| `language_id` | bool | — (IdPatch mengubah file game) | **bukan** `game_lang`/`menu_lang` |

Driver: SharedPreferences `gpu-driver/driver` (DriverStore) + extra Intent;
tidak ada hubungannya dengan ini. `launch.txt` juga menyetel
`RECOMP_PRESENT_MODE=mailbox` dan `RECOMP_ANISO=1` selalu.

Preset env: Performa `POST_AA=0, SHARPEN=0, SHADOW_FILTER=0`; Maksimal render
2x penuh + `POST_AA=1, SHARPEN=0.35+FORCE, ANISO=16, SHADOW_FILTER=0,
FRAMEGEN=0`; Vita3K-like render 2x penuh + `POST_AA=0, SHARPEN=0, ANISO=1,
SHADOW_FILTER=0, FRAMEGEN=0`; Seimbang tidak menambah apa-apa.

### Row in-game yang saat ini mati/ditimpa env

- Selalu mati: `render_scale` (env render), `shadow_filter` (env shadow;
  nilai 2/softer tidak pernah efektif), `anisotropy` (env launch.txt),
  `present_mode` (env launch.txt mailbox).
- Mati hanya pada preset tertentu: `post_aa` (Performa/Maksimal/Vita3K-like),
  `framegen` (Maksimal/Vita3K-like), `sharpen` (Maksimal, via FORCE),
  `render_scale_mode` (Maksimal/Vita3K-like memaksa penuh lewat env render;
  nilai tersimpan sebenarnya menang atas `RECOMP_MIXED_2D`, jadi mode Pintar
  tersimpan bisa membatalkan "2x Penuh" preset — perilaku lama, jangan
  diam-diam diubah).
- `aspect_ratio` mati hanya saat pref fullscreen. `hud_display`/`sharpen`/
  `render_scale_mode` tersimpan menang atas env default-nya.

## Pemetaan key <-> kontrol launcher

Sumber kebenaran mesin: `SettingsStore.CATALOG` (57 Def: key, tab, tipe,
default, pilihan/range, Timing, catatan env) + `OSB_MODES/OSB_CTRLS/PAD_BINDS`
untuk key berpola. UI sebaiknya menggenerate row dari katalog, bukan menyalin
daftar ini. Ringkasnya (default dalam kurung):

- **Display**: `render_scale` float 1–6 (1; in-game 1/1.5/2/3/4/5/6),
  `render_scale_mode` 0 Penuh/1 Pintar, `framegen` choice 0/150/200 (v90 pengali x100; legacy 1 = 200 di base 30 saja, kombinasi tidak valid tersimpan tapi tidak aktif),
  `aspect` fit/stretch/fill, `aspect_ratio` native/16:10/3:2/21:9/32:9/window,
  `hud_layout` edges/16:9/stretch, `fullscreen` bool (jangan tampilkan),
  `present_mode` ""/vsync/mailbox/immediate, `post_aa` 0/1 FXAA/2 Fast,
  `sharpen` 0–1 (0.35; slider 0–5 = 0/.18/.35/.55/.75/1),
  `smart_enhance` bool, `smart_mode` 0–3, `smart_sat` 0–200% (100),
  `smart_sharp` 0–200% (100), `smart_contrast` 50–150% (100),
  `smart_bright` −50..50% (0), `anisotropy` 1/2/4/8/16 (Android 1),
  `shadow_filter` 0 asli/1 lembut/2 lebih lembut (default konsumen 1).
- **Game**: `frame_rate` 30/60 (pack hanya mengizinkan itu),
  `game_lang` auto + 20 bahasa Vita, `volume` 0–1,
  `controller_layout` 0 tanya/1 standar/2 PS TV (file game; in-game hanya
  tampil bila game pernah menanyakan layout).
  Tidak tampil untuk Senran (tanpa `RECOMP_GAME_OPTIONS`/cheats): fov,
  view_distance, scenery/character_detail, skip_mission_intros, online,
  online_id, private_server, cheats_on — jangan tampilkan di launcher.
- **Controls**: `osb` auto/on/off, `osb_size` .75–1.5, `osb_alpha` .05–1,
  `osb_layout_preset` standard/compact/wide (mode Emulator saja),
  `osb_touch_mode` emulator/macro/mobile, `osb_mobile_dpad` bool,
  `osb_edit` bool, `vita_touch` bool, `osb_vibrate` bool,
  `stick_{l,r}_sens` .5–2, `stick_{l,r}_dead` 0–.3, `pad_device` teks
  (kosong=auto), `shoulder_buttons` triggers/bumpers,
  `touch_cursor_speed` .25–3, `gyro` bool, `gyro_pose` upright/flat,
  `gyro_sens` .25–3, `camera` light/webcam/dark, `camera_device` teks.
  Berpola per mode (`emulator|macro|mobile`) dan tombol (25 nama di
  `OSB_CTRLS`): `osb_pos_<mode>_<ctrl>`="x,y", `osb_scale_<mode>_<ctrl>` .5–2,
  `osb_label_<mode>_<ctrl>` teks, `osb_macro_<mode>_custom0..7` bit hex
  (mask F3F9). `pad_bind_*` 17 key (`PAD_BINDS`): nama tombol pad/`none`/kosong.
  Aksi tanpa key: reset posisi/ukuran (`resetPrefixed`), recentre gyro,
  lampu kamera — hanya in-game.
- **Performance**: `hud_display`+`osd` berpasangan (`setHudDisplay`),
  `hud_cpu/gpu/power/fps/graph/ram/tmp` bool, `hud_perf_layout` 0/1,
  `hud_x/hud_y` 0–1, `perf_log` bool. (Sharpen/framegen sama dengan Display;
  FPS sekarang read-only in-game.)
- **Help**: `menu_lang` auto/en/de; reset semua (`resetAll`, identitas
  dipertahankan seperti in-game); about/copy sysinfo/open log = aksi in-game,
  padanannya di launcher System (export log) sudah ada.

Bukan ini sama sekali: preset, GPU driver, patch Bahasa Indonesia
(`language_id`), export log/crash. Tiga "bahasa" berbeda: patch ID (file game),
`game_lang` (bahasa sistem Vita, restart), `menu_lang` (menu overlay).

## Live vs hanya sebelum game jalan

Dari launcher **semua** perubahan berlaku Main berikutnya (runtime baca sekali;
proses `:game` terpisah). Menulis saat game jalan tidak terbaca dan bisa ditimpa
save runtime untuk key yang sama. `Def.timing` hanya untuk label UI dan
menjelaskan rasa in-game: LIVE (framegen, post_aa, sharpen, smart_*, hud_*,
volume, gyro*, frame_rate, aspect, hud_layout, touch_cursor_speed, menu_lang),
NEXT_SCENE (render_scale, render_scale_mode, anisotropy, shadow_filter),
MENU_CLOSE (semua osb_*, stick_*, pad_bind_*, shoulder_buttons, pad_device),
RESTART (present_mode, game_lang, controller_layout, aspect_ratio, fullscreen).

## Instruksi integrasi koordinator (persis)

1. UI (`SetupActivity`, agent UI): buat `SettingsStore store = new
   SettingsStore(this);` sekali; generate row dari `SettingsStore.byTab(tab)`;
   nilai tampil `store.get(key)` (sudah termasuk default), sumber
   `store.source(key)` untuk tanda "default", badge ditimpa dari
   `def.envShadow` + `SettingsStore.presetShadowedKeys(preset)`.
   Tulis: `store.set/setInt/setBool/setFloat` di thread latar (IO kecil tapi
   jangan di UI thread), tangkap `IOException` -> toast gagal simpan.
   Pasangan khusus: HUD `setHudDisplay`, Smart mode `applySmartMode`
   (+ slider manual juga `setInt("smart_mode",3)`), reset posisi/ukuran
   `resetPrefixed("osb_pos_"+mode+"_")` / `"osb_scale_"+mode+"_"`,
   reset semua `resetAll()` dengan konfirmasi. Refresh row di `onResume`
   (store tidak meng-cache; perubahan in-game langsung terbaca).
2. Cermin pref lama — wajib berpasangan, kalau tidak sinkron bohong:
   perubahan render/shadow/aspect/hud di launcher lewat
   `store.exportRenderChoice(this, v)` / `exportShadowChoice` /
   `exportAspectChoice` / `exportHudChoice` (menulis pref + ini sekaligus),
   dan di `onResume` panggil keempat `import*Choice(this)` supaya perubahan
   in-game tercermin ke pref sebelum kartu/dialog membaca pref.
   `importRenderChoice` mengembalikan null untuk skala in-game 3x–6x (pref
   tidak bisa mewakili): UI tampilkan nilai `render_scale` apa adanya dan
   jangan paksa turun. `shadow_filter=2` dan rasio widescreen selain
   native/window juga lossy di pref; nilai ini tetap utuh.
3. Env `NativActivity` — pilih satu, jangan setengah:
   - **A (minimal, perilaku lama utuh)**: env tetap seperti sekarang. Maka UI
     WAJIB memberi badge "ditimpa" pada key di `presetShadowedKeys` dan tidak
     menjanjikan row mati (render_scale bebas, shadow 2, anisotropy,
     present_mode) berpengaruh. Sinkron tetap dua arah untuk nilai, efek
     mengikuti env.
   - **B (penuh, disarankan bertahap)**: env hanya jadi default bila ini belum
     punya nilai, kecuali preset yang memang memaksa: render
     `RECOMP_RENDER_SCALE` hanya bila `!store.has("render_scale")` (atau preset
     Maksimal/Vita3K-like), shadow hanya bila `!has("shadow_filter")`, aspect
     hanya bila `!has("aspect_ratio")`. `launch.txt`: hapus `RECOMP_ANISO=1`
     (default Android memang 1; Maksimal tetap 16) dan `RECOMP_PRESENT_MODE`
     hanya setelah uji HP — mailbox+2 adalah present terbaik terbukti, default
     ini kosong berarti vsync di Android, jadi bila env dilepas tulis dulu
     `present_mode=mailbox` sebagai default tersimpan agar perilaku tidak
     berubah diam-diam. Setiap pelepasan env = perubahan perilaku, uji per
     item di HP, jangan digabung dengan perubahan UI lain.
4. Jangan menulis ini dari launcher selagi proses `:game` hidup mengharapkan
   efek live; labeli semua row launcher "berlaku mulai Main berikutnya"
   (RESTART boleh ditambah "perlu restart game" untuk kejelasan in-game).
5. Uji: compile saja tidak cukup. Di HP: ubah tiap tab di launcher -> Main ->
   cek menu in-game sama; ubah in-game -> keluar -> launcher sama; render
   2x Pintar + shadow lembut + HUD mati bolak-balik; reset semua tidak
   menghilangkan save/identitas; log sesi tidak menunjukkan env menimpa yang
   baru diubah.

## Batasan yang disengaja

- `SettingsStore` tidak mengubah pref preset/driver/language dan tidak
  menerapkan preset ke ini: preset tetap bundel env, key yang ditimpanya
  diekspos untuk badge. Menerapkan preset sebagai tulisan ini akan membuat
  sisa bundel menempel setelah pindah ke Seimbang.
- Key tak dikenal/berpola lolos validasi katalog (tetap kena batas
  key/value); UI hanya boleh menawarkan key katalog + pola terdokumentasi.
- Belum diuji di HP; teruji compile `javac --release 11` terhadap android.jar
  dan uji host logika file (merge layer, drop override, clamp, reset,
  same-file fallback). APK tidak di-build untuk pekerjaan ini.
