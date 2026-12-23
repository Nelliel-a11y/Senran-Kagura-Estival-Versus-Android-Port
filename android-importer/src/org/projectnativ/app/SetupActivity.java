/* The first screen of a game exported by vitarecomp export-apk (pipeline/apk.py): it puts the game's files (app0) into
 * (Modified for the Senran Kagura PKG importer build: a third mode, "importer", in data.txt makes this screen
 * ask for the player's own PKG + work.bin and decrypt them on-device with PkgImporter, in Indonesian.
 * Upstream: Project Nativ / nativ-SP, GPL-2.0-or-later.)
 * the app's data folder (Android/data/<package>/files/fs/app0), then starts the game (NativActivity).
 * assets/nativ/data.txt says how they come:
 *   mode inside   the APK carries them (assets/nativ-data/app0.zip): unpacked on the first start, with a progress bar
 *   mode apart    a data file the player copied to the device beside the APK (<name>-data.zip): picked in Android's
 *                 file picker -- or opened with this app from a file manager -- and unpacked from there
 *   id <hex>      which files: a data file names its id in its first entry (nativ-data.txt); another game's is refused.
 *                 fs/app0.id records the id unpacked: a new APK with other files unpacks again
 * Files pushed by `vitarecomp export-apk --install` (adb) come with their app0.id: nothing to unpack. */
package org.projectnativ.app;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.res.AssetFileDescriptor;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.media.MediaPlayer;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.system.Os;
import android.os.StatFs;
import android.provider.OpenableColumns;
import android.util.Log;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.EditText;
import android.widget.SeekBar;
import android.widget.TextView;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

public class SetupActivity extends Activity {
    private static final String TAG = "Nativ";
    private static final int PICK = 1;
    private static final int PICK_DRIVER = 2;
    private static final int SAVE_LOGS = 3;
    private static final int SAVE_CRASH_REPORT = 4;
    private static final int PICK_LOGS_TREE = 5;   // v97: folder logs Drive (SAF pemilik)
    private static final int PICK_PKG = 10;
    private static final int PICK_WORK = 11;
    private static final int PICK_ADDON_PKG = 12;
    private static final int PICK_ADDON_WORK = 13;
    private static final int PICK_CHEATS = 14;   // v112: file cheat VitaCheat .psv milik pemain
    private static final int PICK_MOD = 15;      // v117: mod .zip milik pemain (MODS)
    private static final int PICK_ADDON_ZIP = 16; // v119: update/DLC .zip (app/patch/addcont)
    private static final int PICK_ADDON_ZIP_WORK = 17; // v164: work.bin untuk zip PFS terenkripsi
    private static final int SAVE_SETTINGS_BACKUP = 18; // save setting APK (tanpa mod)
    private static final int PICK_SETTINGS_BACKUP = 19; // restore setting APK (tanpa mod)
    private PkgImporter.Kind pendingAddonKind;
    private Uri pendingAddonPkg;
    private Uri pendingAddonZip;   // v164: zip PFS menunggu work.bin
    private boolean badUpdateWarned;   // v164: toast layer update rusak sekali per proses
    private final HashMap<String, String> info = new HashMap<>();
    private TextView text;
    private ProgressBar bar;
    private Button pick;
    private Button pickPkg;
    private Button pickWork;
    private Button importButton;
    private Uri pkgUri;
    private Uri workUri;
    private String pkgName;
    private String workName;
    private Button playButton;
    private Button settings;
    private DriverStore drivers;
    private Integer gpuFamily;
    private String gpuName;   /* v156: nama GPU sebenarnya untuk rekomendasi driver */
    private File fs;
    private volatile boolean busy;
    private CardMenuView menu;
    private ScrollView importScroll;
    /* v47: video background launcher (assets/launcher/bg_loop.mp4, 1280x720
     * 24 fps tanpa trek audio, loop mulus hasil crossfade 1 dtk di asetnya).
     * Hanya jalan saat menu kartu tampil dan activity resumed; pause di
     * onPause (game jalan / file picker / background), saat layar import
     * atau progress patch tampil, dan posisinya dipertahankan (bukan stop)
     * supaya resume langsung lanjut. Gagal muat -> gradasi lama. */
    private SurfaceView bgSurface;
    private MediaPlayer bgPlayer;
    private boolean bgSurfaceReady;
    private boolean bgPrepared;
    private boolean bgFailed;
    private boolean activityResumed;
    private boolean menuShown;
    private IdPatch idPatch;
    private SettingsStore settingsStore;
    private int fbPendingSaveSlot = -1;   /* preload: slot save default terbaru untuk launch ini (panel native bisa mengganti) */
    private boolean controlLegendShowing;   // v99 first-run legend guard
    /* Cache status bahasa untuk kartu LANGUAGE + dialog: diisi thread latar
     * (state.json + ukuran file), onDraw hanya membaca field ini. */
    private volatile String languageLabelCache = "English";
    private volatile String languageDetailCache = "";
    private volatile boolean languageAppliedCache;
    /* v49: patch ID terpasang tapi versi jurnal != versi paket di APK
     * (0.2.0 -> 0.2.1): memilih lagi Bahasa Indonesia menjalankan migrasi
     * rollback-otomatis + apply baru, bukan toast "sudah aktif". */
    private volatile boolean languagePatchOutdatedCache;
    /* v49 bahasa UI launcher: pref senran/ui_lang ("id" default | "en"),
     * TERPISAH dari patch bahasa game (senran/language_id + IdPatch) dan
     * dari menu_lang/game_lang in-game. Semua label launcher lewat t(). */
    private Boolean uiEnglishCache;
    private boolean uiEnglish() {
        if (uiEnglishCache == null)
            uiEnglishCache = "en".equals(getSharedPreferences("senran", MODE_PRIVATE)
                    .getString("ui_lang", "id"));
        return uiEnglishCache;
    }
    private String t(String id, String en) { return uiEnglish() ? en : id; }
    private void setUiLanguage(boolean english) {
        getSharedPreferences("senran", MODE_PRIVATE).edit()
                .putString("ui_lang", english ? "en" : "id").commit();
        uiEnglishCache = english;
        refreshFpsLabelCache();
        refreshLauncherLabels();
        refreshLanguageCacheAsync();
        if (menu != null) menu.refresh();
        toast(t("Bahasa UI launcher: Indonesia. Teks game tidak berubah.",
                "Launcher UI language: English. Game text is unchanged."));
    }
    /* Label tombol layar import/progress (di luar menu kartu): diperbarui
     * saat bahasa UI diganti dan sekali di onCreate. */
    private void refreshLauncherLabels() {
        if (pick != null) pick.setText(t("Pilih file data game", "Choose the game data file"));
        if (playButton != null) playButton.setText(t("Main", "Play"));
        if (settings != null && !busy)
            settings.setText(t("Pengaturan", "Settings"));
        if (pickPkg != null) pickPkg.setText(pkgName != null
                ? "1. PKG: " + pkgName
                : t("1. Pilih file PKG game", "1. Choose the game PKG file"));
        if (pickWork != null) pickWork.setText(workName != null
                ? "2. work.bin: " + workName
                : t("2. Pilih file work.bin", "2. Choose the work.bin file"));
        if (importButton != null) importButton.setText(
                t("3. Import dan dekripsi", "3. Import and decrypt"));
    }
    /* Judul kartu/panel mengikuti bahasa UI (dulu selalu Inggris). */
    /* Urutan menu launcher v197 (UI saja, key/nilai/preset tidak berubah):
     * MAIN, GRAFIK, PERFORMA, TAMPILAN, MODS, KONTROL, BAHASA, DRIVER,
     * SISTEM. DRIVER kembali jadi menu utama (v194-v196 sempat jadi satu
     * baris di SISTEM); panel/fungsi driver sama persis, baris SISTEM-nya
     * dihapus supaya tidak dobel. Shortcut FREE BATTLE tetap tidak ada;
     * Free Battle cukup dari Nirkabel di dalam game. */
    private String menuTitle(int i) {
        switch (i) {
            case 0: return t("MAIN", "PLAY");
            case 1: return t("GRAFIK", "GRAPHICS");
            case 2: return t("PERFORMA", "PERFORMANCE");
            case 3: return t("TAMPILAN", "DISPLAY");
            case 4: return "MODS";
            case 5: return t("KONTROL", "CONTROLS");
            case 6: return t("BAHASA", "LANGUAGE");
            case 7: return "DRIVER";
            default: return t("SISTEM", "SYSTEM");
        }
    }
    /* Stage progress dari PkgImporter/IdPatch (kelas lain, tidak disentuh):
     * diterjemahkan di lapisan tampilan saja. */
    private String stageLabel(String stage) {
        if (stage == null) return "";
        switch (stage) {
            case "Memverifikasi PKG dan work.bin":
                return t(stage, "Verifying the PKG and work.bin");
            case "Mendekripsi file game":
                return t(stage, "Decrypting game files");
            case "Mendekripsi executable":
                return t(stage, "Decrypting the executable");
            case "Selesai":
                return t(stage, "Done");
            default: return stage;
        }
    }
    /* Detail status patch dari IdPatch: pola dikenal diterjemahkan,
     * sisanya apa adanya (pesan error sumber). */
    private String languageDetailLabel() {
        String d = languageDetailCache == null ? "" : languageDetailCache;
        if (!uiEnglish()) return d;
        d = d.replace("Patch Bahasa Indonesia tidak tersedia di APK ini",
                      "The Indonesian patch is not available in this APK");
        d = d.replace("Patch terputus di tengah jalan; rollback ke English akan diselesaikan.",
                      "The patch was interrupted; rollback to English will be completed.");
        d = d.replace("Bahasa Indonesia aktif (patch ", "Indonesian is active (patch ");
        d = d.replace("English (file game asli). Patch Bahasa Indonesia ",
                      "English (original game files). Indonesian patch ");
        d = d.replace(" siap dipasang.", " is ready to install.");
        return d;
    }
    /* Editor macro: mode/slot terpilih + antrean tulis berurutan supaya
     * ketukan chip cepat tidak saling menimpa di settings.ini. */
    private String macroEditMode;
    private volatile String macroSummaryCache = "";
    private int macroEditSlot;
    private java.util.concurrent.ExecutorService macroWriteQueue;
    private void writeMacroSetting(String key, String value) {
        if (macroWriteQueue == null)
            macroWriteQueue = java.util.concurrent.Executors.newSingleThreadExecutor();
        macroWriteQueue.execute(() -> {
            try {
                settingsStore.set(key, value);
                refreshMacroSummaryCache();
            }
            catch (Exception e) {
                Log.w(TAG, "gagal menyimpan macro", e);
                runOnUiThread(() -> toast(t("Gagal menyimpan macro: ",
                        "Could not save the macro: ") + e.getMessage()));
            }
        });
    }

    private static String read(InputStream in) throws Exception {
        StringBuilder s = new StringBuilder();
        try (BufferedReader r = new BufferedReader(new InputStreamReader(in, StandardCharsets.UTF_8))) {
            for (String l; (l = r.readLine()) != null; ) s.append(l).append('\n');
        }
        return s.toString();
    }

    private static void parse(String s, HashMap<String, String> into) {
        for (String l : s.split("\n")) { int i = l.indexOf(' '); if (i > 0) into.put(l.substring(0, i), l.substring(i + 1).trim()); }
    }


    /* v49 immersive fullscreen penuh untuk launcher. Tema manifest
     * Theme.DeviceDefault.NoActionBar.Fullscreen hanya menyembunyikan
     * status bar: navigation/gesture bar tetap tampil dan window tidak
     * masuk area display cutout, jadi di HP Nelliel (2400x1080, landscape)
     * muncul bar hitam di kiri + pill gesture (screenshot v48).
     * Perbaikan: layoutInDisplayCutoutMode ALWAYS (SHORT_EDGES di API 29),
     * decorFitsSystemWindows=false, status+navigation bar disembunyikan
     * (transient-by-swipe), bar transparan tanpa contrast scrim, dan
     * diterapkan ulang di onResume/onWindowFocusChanged/sesudah dialog
     * tutup karena file picker + dialog mengembalikan bar sistem. */
    private void applyImmersive() { applyImmersive(getWindow(), false); }

    private static void applyImmersive(Window window, boolean dialog) {
        if (window == null) return;
        if (!dialog) window.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        window.setStatusBarColor(Color.TRANSPARENT);
        window.setNavigationBarColor(Color.TRANSPARENT);
        if (Build.VERSION.SDK_INT >= 29) {
            window.setStatusBarContrastEnforced(false);
            window.setNavigationBarContrastEnforced(false);
        }
        WindowManager.LayoutParams lp = window.getAttributes();
        lp.layoutInDisplayCutoutMode = Build.VERSION.SDK_INT >= 30
                ? WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                : WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        window.setAttributes(lp);
        View decor = window.getDecorView();
        if (Build.VERSION.SDK_INT >= 30) {
            if (!dialog) window.setDecorFitsSystemWindows(false);
            WindowInsetsController controller = decor.getWindowInsetsController();
            if (controller != null) {
                controller.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                controller.hide(WindowInsets.Type.statusBars()
                        | WindowInsets.Type.navigationBars());
            }
        } else {
            decor.setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                    | View.SYSTEM_UI_FLAG_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                    | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }

    /* v49: dialog turunan (preset/render/slider/setting tab/konfirmasi)
     * diselaraskan dengan panel launcher: latar kaca gelap membulat,
     * lebar mengikuti layar landscape, immersive dipertahankan, dan
     * sesudah tutup panel di-refresh + immersive diterapkan ulang. */
    /* ---- Setting launcher diseragamkan dengan menu in-game: panel
     * navy gelap, baris ringkas (bukan kartu besar), tab + pilihan
     * terpilih pill kuning/amber, deskripsi inline di bawah label.
     * Dipakai semua dialog setting lewat showStyled/glassCard/pillBg;
     * hanya tampilan, key/persistensi tidak berubah. ---- */
    /* v109 simplified settings (same list as in-game): hidden rows keep their
     * saved values and preset writes; only the row is gone. */
    private static final java.util.Set<String> HIDDEN_SETTINGS = new java.util.HashSet<>(java.util.Arrays.asList(
            "fullscreen", "osd", "effect_scale", "shadow_filter", "lean_present", "post_fast", "present_pacing",
            "aspect",   /* v189: Baris Pas/Regang/Isi dobel dengan Hor+; baris dihapus, nilai dipaksa Pas (migrateAspectFit), pilihan layar tunggal = aspect_ratio Hor+ */
            "hud_layout", "present_mode",   /* v110: 4 Smart Enhance sliders visible again */
            "hud_scale_w", "hud_scale_h", "hud_opacity", "hud_background", "hud_bg_opacity", "hud_x", "hud_y",
            "osb_layout_preset", "osb_edit", "pad_device", "shoulder_buttons", "touch_cursor_speed",
            "gyro", "gyro_pose", "gyro_sens", "camera", "camera_device", "controller_layout",
            /* v194 baris katalog duplikat pintu launcher lain (nilai/key
             * tetap, hanya barisnya disembunyikan): Efek/Bayangan/Render 3D
             * = baris GRAFIK, cheat_* = dialog Cheat di TAMPILAN,
             * dlc_patch_costume = toggle di SISTEM dekat Update/DLC,
             * miyabi_body_* = pilihan badan di MODS > Karakter > Ikaruga
             * (dulu label mentah miyabi_body_* di tab Game). */
            "effects_mode", "shadow_mode", "sub3d_scale", "mob_low", "mob_low_pct",   /* vc217: mob_low legacy sinkron slider Resolusi mob + persen outline lama, keduanya tidak ditampilkan */
            "cheat_hp", "cheat_sp", "cheat_zeni", "dlc_patch_costume",
            "miyabi_body_normal", "miyabi_body_transform", "yoruichi_body"));
    /* v120: tema launcher sakura emas/merah dari tekstur kiriman Nelliel
     * (assets/launcher/plate_*.png, mockup Miyabi kanan): panel arang
     * hangat, tepi emas, pill terpilih emas, aksen merah crimson.
     * Hanya tampilan; daftar baris/fungsi/persistensi tidak berubah. */
    private static final int PLATE_PANEL = Color.rgb(34, 29, 27);
    private static final int PLATE_ROW = Color.rgb(56, 50, 47);
    private static final int PLATE_ROW_ALT = Color.rgb(44, 39, 37);
    private static final int PLATE_EDGE = Color.argb(150, 201, 162, 75);
    private static final int GOLD = Color.rgb(232, 197, 106);
    private static final int CRIMSON = Color.rgb(178, 24, 38);
    private static final int ACCENT = Color.rgb(212, 175, 55);
    private static final int ACCENT_TEXT = Color.rgb(43, 28, 8);
    private static final int INK = Color.rgb(245, 242, 235);
    private static final int INK_DIM = Color.argb(205, 232, 224, 210);

    private GradientDrawable glassCard(float density, boolean accentEdge) {
        GradientDrawable bg = new GradientDrawable(
                GradientDrawable.Orientation.TL_BR,
                new int[] {PLATE_ROW, PLATE_ROW_ALT});
        bg.setCornerRadius(10 * density);
        bg.setStroke(Math.max(1, Math.round(density)),
                accentEdge ? Color.argb(220, 232, 197, 106) : PLATE_EDGE);
        return bg;
    }

    private GradientDrawable pillBg(float density, boolean selected) {
        GradientDrawable bg = new GradientDrawable(
                GradientDrawable.Orientation.TL_BR,
                selected ? new int[] {Color.rgb(240, 210, 122), Color.rgb(196, 148, 58)}
                         : new int[] {Color.rgb(62, 55, 51), Color.rgb(44, 39, 37)});
        bg.setCornerRadius(8 * density);   /* v195 segmented kotak seperti gambar, warna Senran */
        bg.setStroke(Math.max(1, Math.round(density)),
                selected ? Color.rgb(255, 236, 180) : PLATE_EDGE);
        return bg;
    }

    /* Tombol layar import/progress: plate arang tepi emas; aksi utama
     * (Import/Main) crimson seperti strip plate MAIN. State nonaktif
     * diredupkan lewat StateListDrawable, fungsi tidak berubah. */
    private void styleImportButton(Button b, boolean primary, float density) {
        GradientDrawable on = new GradientDrawable(
                GradientDrawable.Orientation.TL_BR,
                primary ? new int[] {Color.rgb(198, 32, 48), Color.rgb(140, 16, 30)}
                        : new int[] {PLATE_ROW, PLATE_ROW_ALT});
        on.setCornerRadius(10 * density);
        on.setStroke(Math.max(1, Math.round(density)),
                primary ? Color.argb(220, 240, 210, 122) : PLATE_EDGE);
        GradientDrawable off = new GradientDrawable(
                GradientDrawable.Orientation.TL_BR,
                new int[] {Color.rgb(40, 36, 34), Color.rgb(32, 29, 27)});
        off.setCornerRadius(10 * density);
        off.setStroke(Math.max(1, Math.round(density)),
                Color.argb(80, 201, 162, 75));
        StateListDrawable states = new StateListDrawable();
        states.addState(new int[] {-android.R.attr.state_enabled}, off);
        states.addState(new int[] {}, on);
        b.setBackground(states);
        b.setTextColor(new android.content.res.ColorStateList(
                new int[][] {new int[] {-android.R.attr.state_enabled}, new int[] {}},
                new int[] {Color.argb(120, 245, 242, 235), INK}));
        b.setTextSize(16);
        b.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
        int px = Math.round(16 * density), py = Math.round(10 * density);
        b.setPadding(px, py, px, py);
        LinearLayout.LayoutParams lp = (LinearLayout.LayoutParams) b.getLayoutParams();
        if (lp != null) lp.setMargins(0, Math.round(5 * density), 0, Math.round(5 * density));
    }

    private void styleValuePill(Button b, boolean selected, float density) {
        b.setBackground(pillBg(density, selected));
        b.setTextColor(selected ? ACCENT_TEXT : INK);
        b.setTextSize(13);
        b.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        int px = Math.round(12 * density), py = Math.round(5 * density);
        b.setPadding(px, py, px, py);
        b.setMinHeight(Math.round(36 * density));
    }

    private TextView chip(String text, float density) {
        TextView c = new TextView(this);
        c.setText(text);
        c.setTextSize(11);
        c.setTextColor(GOLD);
        c.setBackground(pillBg(density, false));
        int px = Math.round(8 * density), py = Math.round(2 * density);
        c.setPadding(px, py, px, py);
        return c;
    }

    private TextView groupHeading(String text, float density) {
        TextView h = new TextView(this);
        h.setText(text.toUpperCase(java.util.Locale.ROOT));
        h.setTextSize(12);
        h.setLetterSpacing(0.12f);
        h.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        h.setTextColor(INK);
        /* v195: pill grup merah Senran seperti "Picture & screen" */
        GradientDrawable pill = new GradientDrawable();
        pill.setColor(CRIMSON);
        pill.setCornerRadius(8 * density);
        pill.setStroke(Math.max(1, Math.round(density)), PLATE_EDGE);
        h.setBackground(pill);
        h.setPadding(Math.round(12 * density), Math.round(6 * density),
                Math.round(12 * density), Math.round(6 * density));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.setMargins(0, Math.round(14 * density), 0, Math.round(6 * density));
        h.setLayoutParams(lp);
        return h;
    }

    private String timingLabel(SettingsStore.Def def) {
        switch (def.timing) {
            case LIVE: return t("Langsung", "Live");
            case NEXT_SCENE: return t("Scene berikutnya", "Next scene");
            case MENU_CLOSE: return t("Tutup menu", "Menu close");
            default: return t("Main berikutnya", "Next Play");
        }
    }

    private AlertDialog showStyled(AlertDialog.Builder builder) {
        return showStyled(builder, 0.72f);
    }

    private AlertDialog showStyled(AlertDialog.Builder builder, float widthFraction) {
        AlertDialog dialog = builder.create();
        dialog.setOnDismissListener(d -> {
            applyImmersive();
            if (menu != null) menu.refresh();
        });
        dialog.show();
        {   /* v111: dialog buttons in the v120 gold pill style */
            float d0 = getResources().getDisplayMetrics().density;
            Button pos = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
            if (pos != null) styleValuePill(pos, true, d0);
            Button neg = dialog.getButton(AlertDialog.BUTTON_NEGATIVE);
            if (neg != null) styleValuePill(neg, false, d0);
            Button neu = dialog.getButton(AlertDialog.BUTTON_NEUTRAL);
            if (neu != null) styleValuePill(neu, false, d0);
        }
        Window window = dialog.getWindow();
        if (window != null) {
            float density = getResources().getDisplayMetrics().density;
            /* v120 panel arang hangat + tepi emas tipis (tema plate). */
            GradientDrawable bg = new GradientDrawable(
                    GradientDrawable.Orientation.TL_BR,
                    new int[] {Color.rgb(46, 40, 37), PLATE_PANEL,
                               Color.rgb(24, 20, 19)});
            bg.setCornerRadius(18 * density);
            bg.setStroke(Math.max(1, Math.round(density)), PLATE_EDGE);
            window.setBackgroundDrawable(bg);
            window.setDimAmount(0.55f);
            int width = Math.round(getResources().getDisplayMetrics().widthPixels * widthFraction);
            window.setLayout(width, WindowManager.LayoutParams.WRAP_CONTENT);
            applyImmersive(window, true);
        }
        return dialog;
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) applyImmersive();
    }

    @Override
    public void onBackPressed() {
        if (menu != null && menu.getVisibility() == View.VISIBLE && menu.panelOpen())
            menu.closePanel();
        else super.onBackPressed();
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        applyImmersive();
        if (Build.VERSION.SDK_INT < 30) {
            View decor = getWindow().getDecorView();
            decor.setOnSystemUiVisibilityChangeListener(visibility -> {
                if ((visibility & View.SYSTEM_UI_FLAG_FULLSCREEN) == 0)
                    decor.postDelayed(this::applyImmersive, 300);
            });
        }
        File ext = getExternalFilesDir(null);
        fs = new File(ext != null ? ext : getFilesDir(), "fs");
        drivers = new DriverStore(this);
        settingsStore = new SettingsStore(this);
        settingsStore.migrateTextureBudgetV156(this);   /* migrasi v156 pensiun: default texture 256 semua perangkat, nilai tersimpan dihormati */
        settingsStore.migrateAspectFit();   /* v189: gambar selalu Pas, pilihan layar tunggal Hor+ */
        refreshFpsLabelCache();
        idPatch = new IdPatch(fs,
                () -> getAssets().open("id-patch/manifest.json"),
                () -> getAssets().open("id-patch/delta.bin.gz"));
        try { parse(read(getAssets().open("nativ/data.txt")), info); } catch (Exception e) { Log.e(TAG, "no data.txt", e); }
        int padding = Math.round(24 * getResources().getDisplayMetrics().density);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL); box.setGravity(Gravity.CENTER);
        box.setPadding(padding * 2, padding, padding * 2, padding);
        text = new TextView(this); text.setTextColor(INK); text.setTextSize(20); text.setGravity(Gravity.CENTER);
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal); bar.setMax(1000);
        pick = new Button(this);
        pick.setOnClickListener(v -> choose());
        playButton = new Button(this);
        playButton.setOnClickListener(v -> play());
        playButton.setVisibility(android.view.View.GONE);
        settings = new Button(this);
        settings.setOnClickListener(v -> showSettings());
        pickPkg = new Button(this);
        pickPkg.setOnClickListener(v -> chooseImporterFile(PICK_PKG));
        pickWork = new Button(this);
        pickWork.setOnClickListener(v -> chooseImporterFile(PICK_WORK));
        importButton = new Button(this);
        /* v49: tombol layar import tidak boleh terpotong kanan di landscape:
         * teks membungkus, lebar mengikuti kolom (bukan minWidth bawaan). */
        for (Button b : new Button[] {pick, playButton, settings, pickPkg, pickWork, importButton}) {
            b.setSingleLine(false);
            b.setMinWidth(0);
            b.setLayoutParams(new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT));
        }
        /* v120 tema plate sakura di layar import juga. */
        float importDensity = getResources().getDisplayMetrics().density;
        styleImportButton(pick, false, importDensity);
        styleImportButton(pickPkg, false, importDensity);
        styleImportButton(pickWork, false, importDensity);
        styleImportButton(settings, false, importDensity);
        styleImportButton(playButton, true, importDensity);
        styleImportButton(importButton, true, importDensity);
        bar.setProgressTintList(android.content.res.ColorStateList.valueOf(ACCENT));
        refreshLauncherLabels();
        importButton.setEnabled(false);
        importButton.setOnClickListener(v -> runPkgImport());
        pickPkg.setVisibility(android.view.View.GONE);
        pickWork.setVisibility(android.view.View.GONE);
        importButton.setVisibility(android.view.View.GONE);
        box.addView(text); box.addView(bar); box.addView(pick);
        box.addView(pickPkg); box.addView(pickWork); box.addView(importButton);
        box.addView(playButton); box.addView(settings);
        importScroll = new ScrollView(this);
        importScroll.setFillViewport(true);
        importScroll.setBackgroundColor(Color.rgb(28, 23, 21));
        importScroll.addView(box);
        menu = new CardMenuView(this);
        bgSurface = new SurfaceView(this);
        /* Buffer surface tetap 1280x720 (ukuran aset): decoder hardware
         * menggambar 720p, compositor yang men-scale ke layar -- lebih
         * hemat baterai daripada surface seukuran layar 2400x1080. */
        bgSurface.getHolder().setFixedSize(1280, 720);
        bgSurface.getHolder().addCallback(new SurfaceHolder.Callback() {
            @Override public void surfaceCreated(SurfaceHolder holder) {
                bgSurfaceReady = true;
                if (bgPlayer != null) {
                    try { bgPlayer.setSurface(holder.getSurface()); } catch (Exception ignored) { }
                }
                updateBgPlayback();
            }
            @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) { }
            @Override public void surfaceDestroyed(SurfaceHolder holder) {
                bgSurfaceReady = false;
                if (bgPlayer != null) {
                    try {
                        if (bgPlayer.isPlaying()) bgPlayer.pause();
                        bgPlayer.setSurface(null);
                    } catch (Exception ignored) { }
                }
            }
        });
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(Color.rgb(22, 16, 13));
        root.addView(bgSurface);
        root.addView(menu);
        root.addView(importScroll);
        /* Video 16:9 di-crop-fill ke layar (mis. 2400x1080): view diperbesar
         * melewati tepi dan ditengahkan, tanpa squash. */
        root.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, orr, ob) -> {
            int rw = r - l, rh = b - t;
            if (rw <= 0 || rh <= 0) return;
            int vw, vh;
            if (rw * 9 > rh * 16) { vw = rw; vh = rw * 9 / 16; }
            else { vh = rh; vw = rh * 16 / 9; }
            FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) bgSurface.getLayoutParams();
            if (lp == null || lp.width != vw || lp.height != vh) {
                FrameLayout.LayoutParams next = new FrameLayout.LayoutParams(vw, vh);
                next.gravity = Gravity.CENTER;
                bgSurface.setLayoutParams(next);
            }
        });
        setContentView(root);
        setupBgVideo();
        String title = getApplicationInfo().loadLabel(getPackageManager()).toString();
        if (installed() && idPatch.needsRecovery()) {
            // Patch bahasa terputus (apply/rollback belum selesai): selesaikan
            // rollback ke English dulu sebelum menu/game bisa dibuka.
            runLanguageRecovery();
        } else if (installed()) {
            ready();
            refreshLanguageCacheAsync();
        } else if ("importer".equals(info.get("mode"))) {
            pick.setVisibility(android.view.View.GONE);
            bar.setVisibility(android.view.View.GONE);
            pickPkg.setVisibility(android.view.View.VISIBLE);
            pickWork.setVisibility(android.view.View.VISIBLE);
            importButton.setVisibility(android.view.View.VISIBLE);
            text.setText(title + t("\n\nGame belum diimport. Pilih PKG Senran Kagura Estival Versus "
                    + "US PCSE00787 v1.00 dan work.bin pasangan-nya. Keduanya didekripsi di HP ini "
                    + "(sekali saja); sesudah itu game langsung bisa dimainkan.",
                    "\n\nThe game is not imported yet. Choose the Senran Kagura Estival Versus "
                    + "US PCSE00787 v1.00 PKG and its matching work.bin. Both are decrypted on this "
                    + "phone (once only); after that the game can be played right away."));
        } else if ("inside".equals(info.get("mode"))) {
            pick.setVisibility(android.view.View.GONE);
            text.setText(title + t("\n\nMenyiapkan file game (sekali saja)...",
                    "\n\nPreparing the game's files (only this once)..."));
            unpack(null, parseLong(info.get("bytes")));
        } else {
            bar.setVisibility(android.view.View.GONE);
            text.setText(title + t("\n\nFile game belum ada di sini. Salin ",
                    "\n\nThe game's files are not here yet. Copy ") + info.get("file")
                    + t(" (dibuat dengan APK ini) ke perangkat ini, lalu pilih di sini -- atau buka dengan aplikasi ini dari file manager.",
                          " (made with this APK) to this device, then choose it here -- or open it with this app from your file manager."));
            Uri u = getIntent() != null && Intent.ACTION_VIEW.equals(getIntent().getAction()) ? getIntent().getData() : null;
            if (u != null) fromUri(u);
        }
    }

    @Override
    protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        if (i != null && Intent.ACTION_VIEW.equals(i.getAction()) && i.getData() != null && !busy && !installed())
            fromUri(i.getData());
    }

    @Override
    protected void onResume() {
        super.onResume();
        applyImmersive();
        activityResumed = true;
        /* Kembali dari game/file picker: menu kartu yang tampil lagi atau
         * layar import? Turunkan dari visibilitas supaya video resume
         * hanya di menu (play() sempat mematikan menuShown). */
        menuShown = menu != null && menu.getVisibility() == android.view.View.VISIBLE
                && (importScroll == null || importScroll.getVisibility() != android.view.View.VISIBLE);
        updateBgPlayback();
        /* Sinkron dua arah: perubahan setting di dalam game tercermin ke
         * pref launcher sebelum kartu/dialog membaca pref. */
        if (settingsStore != null) {
            settingsStore.importRenderChoice(this);
            settingsStore.importShadowChoice(this);
            settingsStore.importAspectChoice(this);
            settingsStore.importHudChoice(this);
        }
        refreshMacroSummaryCache();
        refreshFpsLabelCache();   /* v88: frame_rate/framegen bisa berubah dalam game */
        if (!busy) playButton.setEnabled(true);
        if (menu != null) menu.refresh();
        if (!busy && installed()) refreshLanguageCacheAsync();
        /* Save terbaru selalu dipakai: tidak ada prompt restore backup
         * lama yang bisa membuang progres/kostum dressing (2026-12-20). */
    }

    @Override
    protected void onPause() {
        /* Game jalan, file picker, atau aplikasi ke background: decoder
         * video berhenti total (hemat baterai), posisi dipertahankan. */
        activityResumed = false;
        updateBgPlayback();
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        if (bgPlayer != null) {
            try { bgPlayer.release(); } catch (Exception ignored) { }
            bgPlayer = null;
        }
        super.onDestroy();
    }

    private boolean bgVideoActive() {
        return bgPrepared && !bgFailed;
    }

    private void setupBgVideo() {
        try {
            bgPlayer = new MediaPlayer();
            bgPlayer.setLooping(true);
            bgPlayer.setVolume(0f, 0f);   // aset memang tanpa trek audio
            bgPlayer.setOnPreparedListener(mp -> {
                bgPrepared = true;
                if (menu != null) menu.refresh();
                updateBgPlayback();
            });
            bgPlayer.setOnErrorListener((mp, what, extra) -> {
                Log.w(TAG, "video background launcher gagal: " + what + "/" + extra);
                bgFailed = true;
                bgPrepared = false;
                if (bgSurface != null) bgSurface.setVisibility(android.view.View.GONE);
                if (menu != null) menu.refresh();
                return true;
            });
            try (AssetFileDescriptor afd = getAssets().openFd("launcher/bg_loop.mp4")) {
                /* aapt2 menyimpan .mp4 tanpa kompresi di APK (terverifikasi),
                 * jadi FD + offset/length ini valid tanpa ekstrak dulu. */
                bgPlayer.setDataSource(afd.getFileDescriptor(), afd.getStartOffset(), afd.getLength());
            } catch (Exception afdError) {
                /* Cadangan bila cara packaging berubah: ekstrak sekali ke
                 * cache lalu putar dari file. */
                File cached = new File(getCacheDir(), "launcher-bg_loop.mp4");
                try (InputStream in = getAssets().open("launcher/bg_loop.mp4");
                     OutputStream out = new FileOutputStream(cached)) {
                    byte[] buf = new byte[1 << 16];
                    for (int k; (k = in.read(buf)) > 0; ) out.write(buf, 0, k);
                }
                bgPlayer.setDataSource(cached.getAbsolutePath());
            }
            if (bgSurfaceReady) bgPlayer.setSurface(bgSurface.getHolder().getSurface());
            bgPlayer.prepareAsync();
        } catch (Exception e) {
            Log.w(TAG, "video background launcher tidak tersedia", e);
            bgFailed = true;
            if (bgPlayer != null) { try { bgPlayer.release(); } catch (Exception ignored) { } bgPlayer = null; }
            if (bgSurface != null) bgSurface.setVisibility(android.view.View.GONE);
        }
    }

    /* Satu-satunya gerbang play/pause video: jalan hanya bila activity
     * resumed DAN menu kartu yang tampil (bukan import/progress patch). */
    private void updateBgPlayback() {
        if (bgPlayer == null || !bgPrepared || bgFailed) return;
        boolean shouldPlay = activityResumed && menuShown && bgSurfaceReady && !isFinishing();
        try {
            if (shouldPlay && !bgPlayer.isPlaying()) bgPlayer.start();
            else if (!shouldPlay && bgPlayer.isPlaying()) bgPlayer.pause();
        } catch (IllegalStateException ignored) { }
    }

    private static long parseLong(String s) { try { return Long.parseLong(s); } catch (Exception e) { return 0; } }

    private boolean installed() {
        try {
            File id = new File(fs, "app0.id");
            return id.isFile() && read(new FileInputStream(id)).trim().equals(info.get("id")) && new File(fs, "app0").isDirectory();
        } catch (Exception e) { return false; }
    }

    /* v120 Free Battle: isolasi save sebelum Main. Backup lama yang belum
     * diputuskan tidak pernah ditimpa diam-diam: tanya dulu. */

    /* v168 rollback basis v157, migrasi SEKALI: lapisan patch 00-update
     * dan mod Kurumi (nama mod.json/slug Kurumi, atau ruled pl19 =
     * context_overlay + karakter 19) dimatikan lewat penanda .off.
     * File tidak dihapus, save/settings/mod lain (Miyabi/sweater/
     * Free Battle) tidak disentuh; pengguna bisa menyalakan lagi
     * manual sesudah tes rollback bersih. Flag prefs memastikan
     * hanya sekali -- pilihan manual sesudahnya tidak ditimpa. */
    private void rollback168AutoOffOnce() {
        android.content.SharedPreferences prefs =
                getSharedPreferences("senran", MODE_PRIVATE);
        if (prefs.getBoolean("rollback168_auto_off_done", false)) return;
        try {
            java.util.List<String> turnedOff = new java.util.ArrayList<>();
            ModStore store = new ModStore(fs);
            if (store.updatePresent() && store.updateEnabled()) {
                updateOffMarker().getParentFile().mkdirs();
                if (!updateOffMarker().isFile()) updateOffMarker().createNewFile();
                turnedOff.add(t("patch/update", "patch/update"));
                Log.w(TAG, "v168 rollback: 00-update auto-OFF once (.off, files preserved)");
            }
            for (ModStore.Mod m : store.list()) {
                String name = m.displayName().toLowerCase(java.util.Locale.ROOT);
                String slug = m.slug == null ? "" : m.slug.toLowerCase(java.util.Locale.ROOT);
                boolean ruledPl19 = m.contextRules > 0 && m.forCharacter(19);
                if (!name.contains("kurumi") && !slug.contains("kurumi") && !ruledPl19)
                    continue;
                if (m.enabled) {
                    store.setEnabled(m, false);
                    turnedOff.add(m.displayName());
                    Log.w(TAG, "v168 rollback: Kurumi mod auto-OFF once folder=" + m.folder
                            + " name=\"" + m.displayName() + "\" ruledPl19=" + ruledPl19
                            + " (.off, files preserved)");
                }
            }
            prefs.edit().putBoolean("rollback168_auto_off_done", true).commit();
            if (!turnedOff.isEmpty())
                toast(t("Rollback v168: " + String.join(", ", turnedOff)
                                + " dimatikan sekali supaya tes bersih (file tetap ada, bisa dinyalakan lagi manual sesudahnya).",
                        "Rollback v168: " + String.join(", ", turnedOff)
                                + " turned OFF once for a clean test (files preserved, can be re-enabled manually afterwards)."));
        } catch (Exception e) {
            /* flag tidak dipasang: dicoba lagi tampil/Main berikutnya */
            Log.e(TAG, "v168 rollback auto-off", e);
        }
    }

    /* v164 rollback aman: lapisan 00-update yang terenkripsi PFS/rusak
     * (kasus patch v1.21 mentah 2026-12-20: game layar hitam, tidak bisa
     * dibuka) dimatikan sebelum Main, file-nya tidak dihapus dan base
     * tidak disentuh. Impor ulang zip-nya + pilih work.bin untuk
     * memasang versi terdekripsi. */
    private void guardBadUpdateLayer() {
        try {
            String problem = new AddonZipStore(fs).installedUpdateProblem();
            if (problem == null) { badUpdateWarned = false; return; }
            if (!updateOffMarker().isFile()) {
                updateOffMarker().getParentFile().mkdirs();
                updateOffMarker().createNewFile();
                Log.w(TAG, "addon update layer auto-OFF (rollback to base): " + problem);
            }
            if (!badUpdateWarned) {
                badUpdateWarned = true;
                toast(t("Lapisan update dimatikan supaya game bisa dibuka: " + problem
                                + ". Game dasar jalan seperti biasa. Impor ulang zip update-nya "
                                + "di SISTEM > Import update / DLC dan pilih work.bin-nya "
                                + "(patch: work.bin game dasar) untuk memasangnya terdekripsi.",
                        "Update layer turned OFF so the game can open: " + problem
                                + ". The base game runs as usual. Re-import the update zip in "
                                + "SYSTEM > Import update / DLC and choose its work.bin "
                                + "(patch: the base game's work.bin) to install it decrypted."));
            }
        } catch (Exception e) {
            Log.e(TAG, "addon update layer guard", e);
        }
    }

    private void play() { play(false); }

    /* MAIN biasa (shortcut=false): tanpa cover/panel, manual.
     * Preload (shortcut=true): token sekali jalan ke native,
     * panel native sejak awal + boot di belakang tanpa pause,
     * Continue ditahan sampai Mulai panel, cover singkat,
     * scene12 apply+counter sekali langsung battle.
     * Keduanya memakai
     * fs/savedata0 TERBARU apa adanya: tidak ada backup-restore,
     * rollback, arsip backup, atau prompt restore di jalur ini, jadi
     * progres + kostum/aksesori/rambut dressing room tidak ditimpa
     * backup lama. Sumber save di-log metadata saja (tanpa isi). */
    private void play(boolean freeBattleShortcut) {
        if (busy || !playButton.isEnabled()) return;
        rollback168AutoOffOnce();   // v168: patch+Kurumi OFF sekali
        guardBadUpdateLayer();
        try {
            Log.i(TAG, new FreeBattleStore(fs).latestSaveInfo()
                    .logLine(freeBattleShortcut ? "launcher-shortcut" : "launcher-main"));
        } catch (Exception e) {
            Log.e(TAG, "freebattle save-source log", e);
        }
        Log.i(TAG, "freebattle v185: MAIN biasa, shortcut/preload launcher dihapus, Free Battle dari Nirkabel in-game");
        playNow(freeBattleShortcut);
    }

    private void playNow(boolean freeBattleShortcut) {
        if (busy || !playButton.isEnabled()) return;
        playButton.setEnabled(false);
        menuShown = false;   // video pause sebelum game jalan; onPause menyusul
        updateBgPlayback();
        Intent game = new Intent(this, NativActivity.class);
        /* v112 fresh-process stock fallback: the previous :game process
         * exited after a custom driver (PanVK) failed device creation
         * and the in-process system retry failed through the still-mapped
         * custom driver. Clear the selection once, tell the player, and
         * play on the stock driver in this fresh process. */
        File extDir = getExternalFilesDir(null);
        File fallbackMarker = new File(extDir != null ? extDir : getFilesDir(), "driver-fallback.txt");
        if (fallbackMarker.isFile()) {
            String detail = "";
            try { detail = read(new FileInputStream(fallbackMarker)).trim(); } catch (Exception ignored) { }
            fallbackMarker.delete();
            drivers.select(null);
            Log.w(TAG, "driver fallback v112: custom driver failed last Play (" + detail
                    + "); selection cleared, stock driver this Play");
            /* v156: nama driver/GPU sebenarnya dari marker, bukan contoh hardcoded */
            String failedDriver = "", failedGpu = "";
            for (String line : detail.split("\n")) {
                if (line.startsWith("driver=")) failedDriver = line.substring(7).trim();
                if (line.startsWith("gpu=")) failedGpu = line.substring(4).trim();
            }
            String who = failedDriver.isEmpty() ? "" : " " + failedDriver;
            String where = failedGpu.isEmpty() ? "" : t(" di ", " on ") + failedGpu;
            toast(t("Driver GPU kustom" + who + " gagal membuat device Vulkan" + where + ". Pilihan driver direset; Main ini memakai driver sistem.",
                    "The custom GPU driver" + who + " failed to create a Vulkan device" + where + ". Driver selection reset; this Play uses the system driver."));
        }
        DriverStore.Driver driver = drivers.selected();
        if (driver != null) {
            game.putExtra(DriverStore.EXTRA_DRIVER, driver.id);
            Log.i(TAG, "driver v112: selected custom driver " + driver.label
                    + " library=" + driver.library + " path=" + driver.directory.getAbsolutePath());
        } else {
            Log.i(TAG, "driver v112: system driver selected");
        }
        game.putExtra("senran_preset", getSharedPreferences("senran", MODE_PRIVATE).getString("preset", "seimbang"));
        game.putExtra("senran_render", getSharedPreferences("senran", MODE_PRIVATE).getString("render", "1x"));
        game.putExtra("senran_hud", getSharedPreferences("senran", MODE_PRIVATE).getBoolean("hud", true));
        game.putExtra("senran_shadow", getSharedPreferences("senran", MODE_PRIVATE).getString("shadow", "asli"));
        game.putExtra("senran_aspect", getSharedPreferences("senran", MODE_PRIVATE).getString("aspect", "asli"));
        game.putExtra("senran_freebattle_shortcut", false); /* v185 shortcut dihapus */
        game.putExtra("senran_freebattle_save_slot",
                -1);
        startActivity(game);
    }

    private void ready() {
        busy = false;
        text.setText(getApplicationInfo().loadLabel(getPackageManager()));
        bar.setVisibility(android.view.View.GONE);
        pick.setVisibility(android.view.View.GONE);
        pickPkg.setVisibility(android.view.View.GONE);
        pickWork.setVisibility(android.view.View.GONE);
        importButton.setVisibility(android.view.View.GONE);
        playButton.setVisibility(android.view.View.GONE);
        settings.setVisibility(android.view.View.GONE);
        importScroll.setVisibility(android.view.View.GONE);
        menu.closePanel();
        menu.setVisibility(android.view.View.VISIBLE);
        menuShown = true;
        updateBgPlayback();
        menu.refresh();
        menu.requestFocus();
        settings.setEnabled(true);
        rollback168AutoOffOnce();   // v168: patch+Kurumi OFF sekali
        guardBadUpdateLayer();   // v164: layer update PFS/rusak -> OFF, base jalan
        maybeShowControlLegendFirstRun();   // v99: sekali saja, sesudah menu siap
    }

    private void showSettings() { showGraphicsSettings(); }

    /* v49: kategori setting membuka panel liquid glass di dalam launcher
     * (ala submenu Storm), bukan AlertDialog daftar polos. Baris panel
     * memanggil dialog turunan yang sama seperti sebelumnya, jadi semua
     * fungsi/setting existing tidak berubah. */
    private void showGraphicsSettings() {
        if (busy) return;
        menu.openPanel(() -> {
            java.util.List<PanelRow> rows = new ArrayList<>();
            /* Preset hanya di PERFORMA (tidak diduplikasi di Grafik). */
            boolean forcing = "maksimal".equals(presetValue()) || "vita3k".equals(presetValue());
            rows.add(new PanelRow(t("Resolusi", "Resolution"), renderLabel()
                    + (forcing ? t(" (ditimpa preset)", " (overridden by preset)") : ""),
                    this::showRenderSettings));
            rows.add(new PanelRow(t("Efek", "Effects"), effectsLabel()
                    + (forcing ? t(" (ditimpa preset)", " (overridden by preset)") : ""),
                    this::showEffectsSettings));
            rows.add(new PanelRow(t("Bayangan", "Shadow"), shadowLabel()
                    + (forcing ? t(" (ditimpa preset)", " (overridden by preset)") : ""),
                    this::showShadowSettings));
            rows.add(new PanelRow(t("Render 3D (menu tetap)", "Render 3D (menus unchanged)"), sub3dLabel()
                    + (forcing ? t(" (ditimpa preset)", " (overridden by preset)") : ""),
                    this::showSub3dSettings));
            /* v194: pintu "Semua setting Tampilan" (tab Display) dihapus
             * dari sini -- tab yang sama satu-satunya dari TAMPILAN, tidak
             * diduplikasi di GRAFIK. */
            return new Panel(menuTitle(1),
                    t("Preset ada di PERFORMA. Maksimal memakai resolusi 2x dan menimpa pilihan ini. Berlaku Main berikutnya.",
                      "The preset is in PERFORMANCE. Maximum uses 2x resolution and overrides these choices. Applies next Play."), 1, rows);
        });
    }

    private void showPerformanceSettings() {
        if (busy) return;
        menu.openPanel(() -> {
            java.util.List<PanelRow> rows = new ArrayList<>();
            rows.add(new PanelRow("Preset", presetLabel(), this::showPresetSettings));
            rows.add(new PanelRow(t("Tampilkan info performa", "Show performance info"), hudLabel(), this::showHudSettings));
            rows.add(new PanelRow(t("Semua setting performa", "All performance settings"), t("Sama seperti dalam game", "Same as in game"),
                    () -> showTabSettings("Performance")));
            return new Panel(menuTitle(2),
                    t("Pilihan info performa dalam game menang atas launcher.",
                      "The in-game performance info choice wins over the launcher."), 2, rows);
        });
    }

    private void showDisplaySettings() {
        if (busy) return;
        menu.openPanel(() -> {
            java.util.List<PanelRow> rows = new ArrayList<>();
            rows.add(new PanelRow(t("Lebar layar", "Screen width"), aspectLabel(), this::showAspectSettings));
            rows.add(new PanelRow(t("Semua setting tampilan", "All display settings"), t("Filter layar dll.", "Screen filter etc."),
                    () -> showTabSettings("Display")));
            rows.add(new PanelRow("Cheat", cheatsLabel(), this::showCheatsSettings));
            /* v194: "Setting game" (tab Game) hanya dari SISTEM dan MODS
             * jadi menu utama, jadi dua pintu duplikat itu dihapus dari
             * TAMPILAN. FREE BATTLE launcher tetap tidak ada (Nirkabel). */
            return new Panel(menuTitle(3),
                    t("Gambar selalu Pas: tidak diregang, tidak dipotong.",
                      "Picture always Fit: never stretched, never cropped."), 3, rows);
        });
    }

    /* v99: legenda kontrol Mobile. Tampil sekali sesudah update/install
     * (flag senran/control_legend_seen_v109; v109 tampil sekali lagi karena wording Tombol Mobile/Control mobile, pengguna lama juga sekali),
     * lalu bisa dibuka kapan saja dari panel KONTROL / tab Controls.
     * Mapping persis touch_controls.h preset Mobile; layout/label/macro
     * kustom tidak disentuh. */
    private String controlLegendText() {
        String base = t("Mode Mobile (tombol di layar = tombol Vita):\n\n"
                + "Attack = Square\nHeavy = Triangle\nDash = Circle\nJump/Loncat = X (Cross)\n"
                + "Skill 1 = L+Square\nSkill 2 = L+Triangle\nSecret = L+Circle\n"
                + "Tenshin = L\nAerial = R, lalu Circle (delay macro)\nFrantic = R, lalu Triangle (delay macro)\nBlock = R\n"
                + "Lock = D-pad atas\nLimit = D-pad bawah\nD-pad = arah Vita\n\n"
                + "Joystick kiri melayang: sentuh dan geser sisi kiri untuk bergerak. "
                + "Kamera: geser di mana pun yang bebas di layar penuh (tombol dan joystick kiri tetap prioritas; setting Area geser kamera). Ketukan singkat di layar = sentuhan "
                + "layar Vita untuk menu. Select/Start di bawah tengah, tombol menu di antara "
                + "keduanya.\n\n"
                + "Daftar ini bisa dibuka lagi kapan saja di KONTROL -> Tombol Mobile.",
                "Mobile mode (on-screen button = Vita button):\n\n"
                + "Attack = Square\nHeavy = Triangle\nDash = Circle\nJump = X (Cross)\n"
                + "Skill 1 = L+Square\nSkill 2 = L+Triangle\nSecret = L+Circle\n"
                + "Tenshin = L\nAerial = R, then Circle (macro delay)\nFrantic = R, then Triangle (macro delay)\nBlock = R\n"
                + "Lock = D-pad up\nLimit = D-pad down\nD-pad = Vita directions\n\n"
                + "Floating left joystick: touch and drag on the left to move. "
                + "Camera: swipe anywhere free on the full screen (buttons and the left joystick keep priority; Camera swipe area setting). A short tap is a Vita touchscreen "
                + "tap for menus. Select/Start are bottom-centre, menu button between them.\n\n"
                + "Reopen this any time in CONTROLS -> Control mobile.");
        return base + macroLegendText();
    }

    /* Macro bawaan sudah di daftar atas (Skill 1/2, Secret, Tenshin, Aerial:
     * satu tombol layar menekan kombinasi Vita sekaligus). Di sini macro
     * kustom pengguna: label + kombinasi aktual per mode Mobile/Macro. */
    private String macroLegendText() {
        StringBuilder sb = new StringBuilder();
        sb.append(t("\n\nMacro: satu tombol menekan beberapa tombol Vita sekaligus. "
                + "Macro bawaan: Skill 1 = L+Square, Skill 2 = L+Triangle, "
                + "Secret = L+Circle, Tenshin = L, Aerial = R lalu Circle, Frantic = R lalu Triangle (jeda langkahnya setting Jeda macro, bawaan 0,3 dtk).",
                "\n\nMacros: one button presses several Vita buttons at once. "
                + "Built-in macros: Skill 1 = L+Square, Skill 2 = L+Triangle, "
                + "Secret = L+Circle, Tenshin = L, Aerial = R then Circle, Frantic = R then Triangle (step gap is the Macro delay setting, default 0.3 s)."));
        boolean any = false;
        if (settingsStore != null) {
            for (String mode : new String[] {"mobile", "macro"}) {
                for (int i = 0; i < 8; i++) {
                    int bits = macroBits(mode, i);
                    if (bits == 0) continue;
                    if (!any) { sb.append(t("\nMacro kustom kamu:", "\nYour custom macros:")); any = true; }
                    String label = settingsStore.get("osb_label_" + mode + "_custom" + i);
                    if (label == null || label.trim().isEmpty()) label = "M" + (i + 1);
                    sb.append("\n- ").append(label.trim()).append(" (").append(mode)
                      .append(") = ").append(macroComboLabel(bits));
                }
            }
        }
        if (!any) sb.append(t("\nBelum ada macro kustom. Buat/ubah di KONTROL -> "
                + "Semua setting kontrol -> Macro kustom (maksimal 8 per mode): "
                + "pilih kombinasi tombol Vita yang ditekan bersamaan, lalu atur "
                + "label, posisi, dan ukurannya.",
                "\nNo custom macros yet. Create/edit them in CONTROLS -> "
                + "All control settings -> Custom macros (up to 8 per mode): "
                + "pick the Vita buttons pressed together, then set label, "
                + "position and size."));
        return sb.toString();
    }

    private void showControlLegend(boolean firstRun) {
        if (controlLegendShowing || isFinishing()) return;
        controlLegendShowing = true;
        float density = getResources().getDisplayMetrics().density;
        int pad = Math.round(18 * density);
        TextView body = new TextView(this);
        body.setText(controlLegendText());
        body.setTextColor(INK);
        body.setTextSize(15);
        body.setPadding(pad, pad / 2, pad, pad / 2);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(body);
        showStyled(new AlertDialog.Builder(this)
                .setTitle(t("Tombol Mobile", "Control mobile"))
                .setView(scroll)
                .setPositiveButton(t("Mengerti", "Got it"), (d, w) -> {
                    if (firstRun) getSharedPreferences("senran", MODE_PRIVATE).edit()
                            .putBoolean("control_legend_seen_v109", true).commit();
                })
                .setOnDismissListener(d -> {
                    controlLegendShowing = false;
                    if (firstRun) getSharedPreferences("senran", MODE_PRIVATE).edit()
                            .putBoolean("control_legend_seen_v109", true).commit();
                }), 0.84f);
    }

    private void maybeShowControlLegendFirstRun() {
        if (busy || controlLegendShowing) return;
        if (getSharedPreferences("senran", MODE_PRIVATE)
                .getBoolean("control_legend_seen_v109", false)) return;
        if (menu != null) menu.postDelayed(() -> {
            if (!busy && activityResumed && !isFinishing()) showControlLegend(true);
        }, 350);
    }

    private void showControlsInfo() {
        if (busy) return;
        refreshMacroSummaryCache();
        menu.openPanel(() -> {
            java.util.List<PanelRow> rows = new ArrayList<>();
            rows.add(new PanelRow(t("Tombol Mobile", "Control mobile"),
                    t("Attack=Square, Jump=X, Skill=L+...", "Attack=Square, Jump=X, Skill=L+..."),
                    () -> showControlLegend(false)));
            /* v194: "Macro kustom" dan "Semua setting Kontrol" dulu dua
             * baris ke tab Controls yang sama (editor macro di atasnya);
             * digabung satu pintu. */
            rows.add(new PanelRow(t("Macro kustom + semua setting kontrol", "Custom macros + all control settings"),
                    macroSummaryLabel(),
                    () -> showTabSettings("Controls")));
            return new Panel(menuTitle(5),
                    t("Mode tombol, macro, dan touchscreen Vita.",
                      "Button modes, macros, and Vita touchscreen."), 5, rows);
        });
    }

    /* v46 LANGUAGE: patch Bahasa Indonesia in-place ke file game terimport
     * (IdPatch), bisa dikembalikan ke English. Pilihan disimpan di pref
     * senran/language_id dan diterapkan lagi sesudah import PKG berikutnya. */
    private boolean languagePref() {
        return getSharedPreferences("senran", MODE_PRIVATE).getBoolean("language_id", false);
    }

    private void refreshLanguageCacheAsync() {
        new Thread(() -> {
            IdPatch.Status s = idPatch.status();
            languageAppliedCache = s.isApplied();
            languagePatchOutdatedCache = s.isApplied()
                    && !s.patchVersion.equals(s.statePatchVersion);
            languageLabelCache = s.isApplied() ? "Bahasa Indonesia"
                    : s.recoveryNeeded ? t("Memulihkan…", "Recovering…")
                    : "unknown".equals(s.phase) ? t("Periksa file game", "Check game files") : "English";
            languageDetailCache = s.detail;
            runOnUiThread(() -> { if (menu != null) menu.refresh(); });
        }, "id-patch-status").start();
    }

    private void chooseLanguage(boolean indonesian) {
        getSharedPreferences("senran", MODE_PRIVATE).edit()
                .putBoolean("language_id", indonesian).apply();
        if (indonesian && languageAppliedCache && languagePatchOutdatedCache) {
            runLanguageChange(true, false);   // migrasi patch usang (IdPatch.apply)
        } else if (indonesian == languageAppliedCache) {
            toast(indonesian ? t("Bahasa Indonesia (teks game) sudah aktif.",
                    "Indonesian (game text) is already active.")
                    : t("English (teks game) sudah aktif.",
                    "English (game text) is already active."));
            refreshLanguageCacheAsync();
        } else {
            runLanguageChange(indonesian, false);
        }
    }

    private void showLanguageSettings() {
        if (busy) return;
        refreshLanguageCacheAsync();
        /* v48: pilihan bahasa tidak pernah tampil karena setMessage() +
         * setSingleChoiceItems() sekaligus. v49: panel launcher dengan dua
         * baris besar yang selalu terlihat + status aktif. */
        menu.openPanel(() -> {
            java.util.List<PanelRow> rows = new ArrayList<>();
            /* Bahasa UI launcher dulu (instan, tersimpan, tanpa patch),
             * lalu bahasa teks game (patch) -- dua pilihan terpisah. */
            rows.add(new PanelRow(t("Bahasa launcher: Indonesia",
                            "Launcher language: Indonesia"),
                    !uiEnglish() ? t("Aktif sekarang", "Active now") : t("Pilih", "Select"),
                    () -> setUiLanguage(false)));
            rows.add(new PanelRow(t("Bahasa launcher: English",
                            "Launcher language: English"),
                    uiEnglish() ? t("Aktif sekarang", "Active now") : t("Pilih", "Select"),
                    () -> setUiLanguage(true)));
            rows.add(new PanelRow(t("Teks game: Bahasa Indonesia", "Game text: Indonesian"),
                    languagePatchOutdatedCache ? t("Perbarui patch", "Update patch")
                            : languageAppliedCache ? t("Aktif sekarang", "Active now")
                            : t("Pasang patch", "Install patch"),
                    () -> { menu.closePanel(); chooseLanguage(true); }));
            rows.add(new PanelRow(t("Teks game: English", "Game text: English"),
                    !languageAppliedCache ? t("Aktif sekarang", "Active now")
                            : t("File game asli", "Original game files"),
                    () -> { menu.closePanel(); chooseLanguage(false); }));
            /* v194: menu_lang (bahasa menu setting dalam game) di panel
             * BAHASA ini dan di tab Game; tab Help dihapus. Key/nilai sama,
             * editor pilihan yang sama (editSetting). Reset semua setting
             * (dulu tombol di tab Help) juga di sini, jadi pintu Help
             * launcher bisa dihapus tanpa menghilangkan fungsi. */
            SettingsStore.Def menuLang = SettingsStore.def("menu_lang");
            if (menuLang != null && settingsStore != null)
                rows.add(new PanelRow(settingLabel("menu_lang"),
                        settingValueLabel(menuLang),
                        () -> editSetting(menuLang, null)));
            rows.add(new PanelRow(t("Reset semua setting", "Reset all settings"),
                    t("Ke default", "To defaults"),
                    this::confirmResetAllSettings));
            return new Panel(menuTitle(6),
                    t("Bahasa launcher dan teks game terpisah. ", "Launcher language and game text are separate. ")
                            + languageDetailLabel(), 6, rows);
        });
    }

    /* Progress patch memakai ulang tampilan progress import (text + bar). */
    private void showPatchProgress(String stage) {
        busy = true;
        menuShown = false;   // progress patch menutupi menu: video pause
        menu.closePanel();
        updateBgPlayback();
        menu.setVisibility(android.view.View.GONE);
        importScroll.setVisibility(android.view.View.VISIBLE);
        pick.setVisibility(android.view.View.GONE);
        pickPkg.setVisibility(android.view.View.GONE);
        pickWork.setVisibility(android.view.View.GONE);
        importButton.setVisibility(android.view.View.GONE);
        playButton.setVisibility(android.view.View.GONE);
        settings.setVisibility(android.view.View.GONE);
        bar.setVisibility(android.view.View.VISIBLE);
        bar.setProgress(0);
        text.setText(stageLabel(stage) + "…");
        if (menu != null) menu.refresh();
    }

    private IdPatch.Progress patchProgress() {
        long[] lastUi = {0};
        return (done, total, stage) -> {
            long now = System.currentTimeMillis();
            if (now - lastUi[0] < 250 && done < total) return;
            lastUi[0] = now;
            int pct = total > 0 ? (int) (done * 100 / total) : 0;
            runOnUiThread(() -> {
                bar.setProgress(total > 0 ? (int) (done * 1000 / total) : 0);
                text.setText(stageLabel(stage) + "… " + pct + "%\n"
                        + (done >> 20) + " / " + (total >> 20) + " MB");
            });
        };
    }

    private void runLanguageChange(boolean indonesian, boolean afterImport) {
        if (busy) return;
        showPatchProgress(indonesian
                ? t("Menerapkan patch Bahasa Indonesia", "Applying the Indonesian patch")
                : t("Mengembalikan bahasa Inggris", "Restoring English"));
        new Thread(() -> {
            String error = null;
            try {
                if (indonesian) idPatch.apply(patchProgress());
                else idPatch.rollback(patchProgress());
            } catch (Exception e) {
                Log.e(TAG, "id patch " + (indonesian ? "apply" : "rollback"), e);
                error = e.getMessage() != null ? e.getMessage() : String.valueOf(e);
            }
            final String message = error;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                ready();
                refreshLanguageCacheAsync();
                if (message == null) {
                    toast(indonesian ? t("Bahasa Indonesia aktif. Selamat bermain!",
                            "Indonesian is active. Enjoy the game!")
                            : t("English aktif.", "English is active."));
                } else {
                    showStyled(new AlertDialog.Builder(this)
                            .setTitle(indonesian ? t("Patch Bahasa Indonesia gagal", "Indonesian patch failed")
                                    : t("Mengembalikan English gagal", "Restoring English failed"))
                            .setMessage((afterImport
                                    ? t("Import PKG selesai dan game tetap bisa dimainkan, "
                                            + "tetapi patch Bahasa Indonesia gagal dipasang.\n\n",
                                        "The PKG import finished and the game is still playable, "
                                            + "but the Indonesian patch could not be installed.\n\n")
                                    : "")
                                    + message
                                    + t("\n\nCoba lagi dari menu BAHASA, atau import ulang PKG "
                                            + "untuk memulihkan file asli.",
                                        "\n\nTry again from the LANGUAGE menu, or re-import the PKG "
                                            + "to restore the original files."))
                            .setPositiveButton("OK", null));
                }
            });
        }, "id-patch").start();
    }

    private void runLanguageRecovery() {
        if (busy) return;
        showPatchProgress(t("Memulihkan file game ke English", "Restoring game files to English"));
        new Thread(() -> {
            String error = null;
            try {
                idPatch.recover(patchProgress());
            } catch (Exception e) {
                Log.e(TAG, "id patch recovery", e);
                error = e.getMessage() != null ? e.getMessage() : String.valueOf(e);
            }
            final String message = error;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                ready();
                refreshLanguageCacheAsync();
                if (message == null) {
                    toast(t("Patch bahasa yang terputus sudah dikembalikan ke English.", "The interrupted language patch has been rolled back to English."));
                } else {
                    showStyled(new AlertDialog.Builder(this).setTitle(t("Pemulihan patch bahasa gagal", "Language patch recovery failed"))
                            .setMessage(message
                                    + t("\n\nFile game mungkin belum utuh. Buka menu BAHASA "
                                            + "untuk mencoba lagi, atau import ulang PKG.",
                                        "\n\nThe game files may not be intact. Open the LANGUAGE menu "
                                            + "to try again, or re-import the PKG."))
                            .setPositiveButton("OK", null));
                }
            });
        }, "id-patch-recovery").start();
    }


    /* v47: editor setting in-game dari launcher. Row digenerate dari
     * SettingsStore.CATALOG (tab Display/Game/Controls/Performance/Help
     * yang sama dengan menu dalam game), membaca/menulis settings.ini yang
     * sama -> sinkron dua arah. Dari launcher semua perubahan berlaku
     * mulai Main berikutnya (runtime membaca sekali saat start). */
    private interface SettingWrite { void run() throws Exception; }

    private void writeSettingAsync(SettingWrite w) {
        new Thread(() -> {
            try { w.run(); }
            catch (Exception e) {
                Log.w(TAG, "gagal menyimpan setting", e);
                runOnUiThread(() -> toast(t("Gagal menyimpan setting: ", "Could not save the setting: ") + e.getMessage()));
            }
            runOnUiThread(() -> { refreshFpsLabelCache(); if (menu != null) menu.refresh(); });
        }, "settings-write").start();
    }

    private String settingLabel(String key) {
        switch (key) {
            case "render_scale": return t("Resolusi", "Resolution");
            case "render_scale_mode": return t("Mode resolusi", "Resolution mode");
            case "effect_scale": return t("Ukuran efek", "Effect size");
            case "lean_present": return t("Penyelesaian gambar ringan", "Light picture finish");
            case "post_fast": return t("Penyelesaian gambar cepat", "Fast picture finish");
            case "mapped_cache": return t("Cache mapped", "Cache mapped");
            case "dlc_patch_costume": return t("Kostum DLC patch", "Patch DLC costumes");
            case "present_pacing": return t("Anti-kedip", "Anti-flicker");
            case "framegen": return t("Framegen", "Framegen");
            case "aspect": return t("Gambar", "Picture");
            case "aspect_ratio": return t("Lebar layar", "Screen width");
            case "hud_layout": return t("Layout info game", "Game info layout");
            case "fullscreen": return t("Layar penuh", "Full screen");
            case "present_mode": return t("Presentasi", "Presentation");
            case "post_aa": return t("Penghalus tepi", "Edge smoothing");
            case "sharpen": return t("Penajaman", "Sharpening");
            case "smart_enhance": return t("Filter layar", "Screen filter");
            case "smart_mode": return t("Mode warna & ketajaman", "Colour & sharpness mode");
            case "smart_sat": return t("Saturasi (warna)", "Saturation (colour)");
            case "smart_sharp": return t("Ketajaman", "Sharpness");
            case "smart_contrast": return t("Kontras", "Contrast");
            case "smart_bright": return t("Kecerahan", "Brightness");
            case "anisotropy": return t("Filter tekstur", "Texture filtering");
            case "effects_mode": return t("Efek", "Effects");
            case "shadow_mode": return t("Bayangan", "Shadow");
            case "sub3d_scale": return t("Render 3D (menu tetap)", "Render 3D (menus unchanged)");
            case "shadow_filter": return t("Tepi bayangan", "Shadow edges");
            case "texture_budget_mb": return t("Ukuran cache tekstur", "Texture cache size");
            case "thread_mode": return t("Mode inti", "Core mode");
            case "frame_rate": return t("FPS", "FPS");
            case "game_lang": return t("Bahasa game", "Game language");
            case "volume": return t("Volume", "Volume");
            case "audio_backend": return t("Mode suara", "Sound mode");
            case "audio_latency": return t("Jeda suara", "Sound delay");
            case "controller_layout": return t("Layout controller", "Controller layout");
            case "osb": return t("Tombol layar", "On-screen buttons");
            case "osb_size": return t("Ukuran tombol", "Button size");
            case "osb_alpha": return t("Kepekatan tombol", "Button opacity");
            case "osb_layout_preset": return t("Tata letak tombol", "Button layout");
            case "osb_touch_mode": return t("Mode tombol layar", "Touch button mode");
            case "osb_labels": return t("Tulisan tombol", "Button labels");
            case "osb_mobile_dpad": return t("D-pad Mobile", "Mobile D-pad");
            case "osb_edit": return t("Atur posisi tombol", "Arrange buttons");
            case "vita_touch": return t("Sentuhan layar Vita", "Vita touchscreen");
            case "osb_vibrate": return t("Getaran tombol", "Button vibration");
            case "stick_l_sens": return t("Kecepatan analog kiri", "Left stick speed");
            case "stick_l_dead": return t("Zona mati analog kiri", "Left stick dead zone");
            case "stick_r_sens": return t("Kecepatan analog kanan", "Right stick speed");
            case "camera_sens": return t("Kecepatan kamera", "Camera speed");
            case "camera_area": return t("Area geser kamera", "Camera swipe area");
            case "analog_follow": return t("Analog mengikuti jari", "Stick follows finger");
            case "macro_step_delay_ms": return t("Jeda macro", "Macro delay");
            case "shader_prep": return t("Siapkan shader di awal", "Prepare shaders at start");
            case "stick_r_dead": return t("Zona mati analog kanan", "Right stick dead zone");
            case "pad_device": return t("Stik game", "Gamepad");
            case "shoulder_buttons": return t("Tombol bahu stik", "Controller shoulder buttons");
            case "touch_cursor_speed": return t("Kecepatan kursor sentuh", "Touch cursor speed");
            case "gyro": return t("Sensor gerak", "Motion sensor");
            case "gyro_pose": return t("Posisi sensor gerak", "Motion sensor position");
            case "gyro_sens": return t("Kecepatan sensor gerak", "Motion sensor speed");
            case "camera": return t("Kamera belakang game", "Game rear camera");
            case "camera_device": return t("Pilihan kamera", "Camera choice");
            case "hud_display": return t("Tampilkan info performa", "Show performance info");
            case "osd": return t("Info performa (pasangan)", "Performance info (paired)");
            case "hud_cpu": return t("Prosesor", "Processor");
            case "hud_gpu": return t("Grafis", "Graphics");
            case "hud_power": return t("Daya", "Power");
            case "hud_fps": return t("FPS", "FPS");
            case "hud_graph": return t("Grafik FPS", "FPS graph");
            case "hud_ram": return t("Memori", "Memory");
            case "hud_tmp": return t("Suhu", "Temperature");
            case "hud_perf_layout": return t("Bentuk info performa", "Performance info layout");
            case "hud_x": return t("Posisi mendatar", "Horizontal position");
            case "hud_y": return t("Posisi tegak", "Vertical position");
            case "hud_scale_w": return t("Panjang info performa", "Performance info length");
            case "hud_scale_h": return t("Lebar info performa", "Performance info width");
            case "hud_opacity": return t("Kepekatan tulisan info", "Info text opacity");
            case "hud_background": return t("Latar info performa", "Performance info background");
            case "hud_bg_opacity": return t("Kepekatan latar info", "Info background opacity");
            case "perf_log": return t("Rekam log performa", "Record performance log");
            case "freq_test": return t("Mode performa", "Performance mode");
            case "adpf": return t("ADPF (hint performa Android)", "ADPF (Android performance hint)");
            case "mob_res_pct": return t("Resolusi mob", "Mob resolution");
            case "mob_low": return t("Render mob 0,5x (lama)", "Mob render 0.5x (legacy)");
            case "mob_low_pct": return t("Garis tepi mob dikurangi", "Mob outlines reduced");
            case "diag_hitch": return t("Log frame lambat", "Slow-frame log");
            case "cheat_hp": return t("HP tak terbatas", "Infinite HP");
            case "cheat_sp": return t("SP tak terbatas", "Infinite SP");
            case "cheat_zeni": return t("Zeni maksimum", "Max zeni");
            case "menu_lang": return t("Bahasa menu", "Menu language");
            case "miyabi_body_normal": return t("Mod Miyabi: badan Normal", "Miyabi mod: Normal body");
            case "miyabi_body_transform": return t("Mod Miyabi: badan Transform", "Miyabi mod: Transform body");
            case "yoruichi_body": return t("Mod Yoruichi: badan dress Ryofu", "Yoruichi mod: Ryofu dress body");
            default: return key;
        }
    }

    /* v80: penjelasan singkat tiap setting launcher (ID/EN), tampil di
     * bawah label di dialog tab. Key/default/range tidak berubah. */
    private String settingHelp(String key) {
        switch (key) {
            case "render_scale": return t("Lebih tinggi lebih tajam, tetapi lebih berat dan panas. Di atas 2x perlu konfirmasi.", "Higher is sharper, but heavier and hotter. Above 2x needs confirmation.");
            case "render_scale_mode": return t("Full memakai resolusi utama untuk semua gambar. Smart menurunkan efek dan gambar 2D.", "Full uses the main resolution for everything. Smart lowers effects and 2D.");
            case "effect_scale": return t("Resolusi efek dan gambar 2D besar. Lebih rendah lebih ringan, efek lebih lembut.", "Resolution for effects and large 2D. Lower is lighter, with softer effects.");
            case "lean_present": return t("Melewati Filter layar agar lebih ringan. Pilihan Filter layar tetap tersimpan.", "Skips the Screen filter to stay lighter. Screen filter choices are kept.");
            case "post_fast": return t("Filter layar dikerjakan lebih awal agar lebih ringan; gambar sedikit lebih lembut.", "Runs the Screen filter earlier to stay lighter; the picture is slightly softer.");
            case "mapped_cache": return t("Memakai lagi gambar yang sama agar permainan lebih stabil. Default nyala di semua HP; pilihan tersimpan tetap dipakai.", "Reuses the same graphics so play stays steadier. Default on on all phones; your saved choice is kept.");
            case "dlc_patch_costume": return t("Mendaftarkan kostum dari patch DLC. Default mati; kostum belum tentu tampil di ruang ganti.", "Registers costumes from the patch DLC. Default off; costumes may not show in the dressing room.");
            case "present_pacing": return t("Mengurangi kedip saat grafis sangat sibuk. Default nyala.", "Reduces flicker when graphics are very busy. Default on.");
            case "framegen": return t("Menambah frame buatan di antara frame asli (30\u219245/60, 45\u219290, 60\u2192120; output 90/120 eksperimental dan dibatasi Hz panel). Bisa terasa kurang responsif; mati saat video.", "Adds made-up frames between real frames (30\u219245/60, 45\u219290, 60\u2192120; 90/120 output is experimental and limited by panel Hz). May feel less responsive; off during videos.");
            case "aspect": return t("Selalu Pas: gambar utuh, tidak diregang atau dipotong.", "Always Fit: the whole picture, never stretched or cropped.");
            case "aspect_ratio": return t("Asli 16:9, layar penuh lebih lebar, atau 21:9 lebih lebar. Video tetap 16:9.", "Original 16:9, full screen wider, or 21:9 wider. Videos stay 16:9.");
            case "hud_layout": return t("Pilihan posisi info game yang tersimpan.", "The saved game info position choice.");
            case "fullscreen": return t("Permainan selalu tampil mendatar layar penuh.", "The game always shows in full-screen landscape.");
            case "present_mode": return t("Cara frame ditampilkan ke layar. Berlaku Main berikutnya.", "How frames are shown on screen. Applies next Play.");
            case "post_aa": return t("Menghaluskan tepi yang bergerigi. Pilihan cepat lebih ringan.", "Smooths jagged edges. The fast choice is lighter.");
            case "sharpen": return t("Membuat gambar akhir lebih tajam. 0 berarti mati.", "Makes the final picture sharper. 0 means off.");
            case "smart_enhance": return t("Filter layar untuk warna dan ketajaman. Default mati.", "Screen filter for colour and sharpness. Default off.");
            case "smart_mode": return t("Pilihan siap pakai untuk empat pengaturan di bawah. Menggeser salah satu menjadi Kustom.", "Ready-made choice for the four settings below. Moving one makes it Custom.");
            case "smart_sat": return t("100% berarti tidak berubah.", "100% means unchanged.");
            case "smart_sharp": return t("100% berarti tidak berubah.", "100% means unchanged.");
            case "smart_contrast": return t("100% berarti tidak berubah.", "100% means unchanged.");
            case "smart_bright": return t("0 berarti tidak berubah.", "0 means unchanged.");
            case "anisotropy": return t("Membuat tekstur tetap tajam saat dilihat miring. Lebih tinggi lebih berat.", "Keeps textures sharp when seen at an angle. Higher is heavier.");
            case "effects_mode": return t("Penuh: semua efek persis asli (Maksimal memakai ini). Dikurangi: partikel/efek transparan 0,5x, semua dipertahankan bila layer bisa jalan, separuh dikurangi hanya fallback; karakter utama/bos/playable/menu/HUD tetap penuh. Mati: efek disembunyikan.", "Full: all effects exact (Maximum uses this). Reduced: transparent particles/effects at 0.5x, all kept when the layer can run, half thinned only as fallback; main/boss/playable/menu/HUD stay full. Off: effects hidden.");
            case "shadow_mode": return t("Asli seperti game. Setengah lebih ringan. Mati paling ringan tanpa bayangan. Maksimal memakai Asli.", "Original as in the game. Half is lighter. Off is lightest with no shadow. Maximum uses Original.");
            case "sub3d_scale": return t("Menurunkan resolusi dunia 3D saja; menu dan tulisan tetap jelas. Maksimal mematikannya.", "Lowers only the 3D world resolution; menus and text stay clear. Maximum turns it off.");
            case "shadow_filter": return t("Mengatur kelembutan tepi bayangan.", "Sets how soft shadow edges are.");
            case "texture_budget_mb": return t("Batas memori untuk tekstur. Terlalu kecil bisa tersendat; terlalu besar memakai lebih banyak memori.", "Memory limit for textures. Too small can stutter; too large uses more memory.");
            case "thread_mode": return t("Normal adalah bawaan. Pilihan lain mengutamakan kestabilan atau suara. Berlaku Main berikutnya.", "Normal is the default. Other choices favour stability or sound. Applies next Play.");
            case "frame_rate": return t("30 FPS adalah bawaan game. 45/60 FPS lebih berat. 90/120 FPS eksperimental: jauh lebih berat; aplikasi meminta mode layar 90/120 Hz (panel Hz lebih rendah tetap membatasi frame unik yang tampil walau game jalan 90/120); video tetap 30 FPS.", "30 FPS is the game default. 45/60 FPS is heavier. 90/120 FPS experimental: much heavier; the app requests a 90/120 Hz display mode (a lower-Hz panel still limits the unique frames shown even if the game runs 90/120); videos stay 30 FPS.");
            case "game_lang": return t("Bahasa sistem yang dilihat game, terpisah dari teks game dan menu setting.", "System language the game sees, separate from game text and the settings menu.");
            case "volume": return t("Mengatur volume suara game.", "Sets the game sound volume.");
            case "audio_backend": return t("Pilihan cara suara diputar. Berlaku Main berikutnya.", "Choice of how sound is played. Applies next Play.");
            case "audio_latency": return t("Cepat paling responsif. Stabil membantu suara putus-putus, tetapi suara sedikit lebih telat.", "Fast is most responsive. Stable helps broken-up sound, but sound is slightly later.");
            case "controller_layout": return t("Tata letak stik yang dipakai game. Berlaku Main berikutnya.", "Controller layout the game uses. Applies next Play.");
            case "osb": return t("Menampilkan tombol sentuh otomatis, selalu, atau tidak sama sekali.", "Shows touch buttons automatically, always, or not at all.");
            case "osb_size": return t("Ukuran semua tombol layar.", "Size of all on-screen buttons.");
            case "osb_alpha": return t("Lebih kecil berarti tombol lebih transparan.", "Smaller means more transparent buttons.");
            case "osb_layout_preset": return t("Tata letak tombol untuk mode Emulator.", "Button layout for Emulator mode.");
            case "osb_touch_mode": return t("Pilih Emulator, Macro, atau Mobile.", "Choose Emulator, Macro, or Mobile.");
            case "osb_labels": return t("Menampilkan tulisan pada tombol layar. Mati hanya menampilkan gambar tombol.", "Shows words on on-screen buttons. Off shows only the button pictures.");
            case "osb_mobile_dpad": return t("Menampilkan D-pad pada mode Mobile.", "Shows the D-pad in Mobile mode.");
            case "osb_edit": return t("Menggeser posisi dan ukuran tombol saat bermain.", "Move button position and size while playing.");
            case "vita_touch": return t("Sentuhan layar diteruskan sebagai sentuhan Vita untuk menu game.", "Screen touch is passed as Vita touch for game menus.");
            case "osb_vibrate": return t("HP bergetar saat tombol layar ditekan.", "The phone vibrates when an on-screen button is pressed.");
            case "stick_l_sens": return t("Lebih besar berarti analog bergerak lebih cepat.", "Larger means the stick moves faster.");
            case "stick_l_dead": return t("Gerakan analog kecil diabaikan. 0% adalah bawaan.", "Small stick movement is ignored. 0% is the default.");
            case "stick_r_sens": return t("Lebih besar berarti analog bergerak lebih cepat.", "Larger means the stick moves faster.");
            case "camera_sens": return t("Kecepatan geser kamera. 100% adalah bawaan.", "Camera swipe speed. 100% is the default.");
            case "camera_area": return t("Layar penuh: geser di tempat bebas mana pun. Tombol tetap bisa ditekan.", "Full screen: swipe anywhere free. Buttons can still be pressed.");
            case "analog_follow": return t("Seberapa jauh dasar analog mengikuti jari.", "How far the stick base follows your finger.");
            case "macro_step_delay_ms": return t("Jeda antara dua tombol pada macro Frantic dan Aerial. 0 berarti bersamaan.", "Gap between the two buttons in Frantic and Aerial macros. 0 means together.");
            case "shader_prep": return t("Pertama kali main semua program shader dari file game dikompilasi dulu sebelum main (bisa lama, ada tombol Lewati); start berikutnya disiapkan di belakang. Berlaku Main berikutnya/restart.", "First play compiles every shader program in the game files before play (can take a while, Skip available); later starts prepare in the background. Applies next Play/restart.");
            case "stick_r_dead": return t("Gerakan analog kecil diabaikan. 0% adalah bawaan.", "Small stick movement is ignored. 0% is the default.");
            case "pad_device": return t("Nama stik game. Kosong berarti otomatis.", "Gamepad name. Empty means automatic.");
            case "shoulder_buttons": return t("Memetakan tombol bahu ke L2/R2 atau L1/R1.", "Maps shoulder buttons to L2/R2 or L1/R1.");
            case "touch_cursor_speed": return t("Kecepatan kursor sentuh.", "Touch cursor speed.");
            case "gyro": return t("Memakai sensor gerak HP sebagai sensor gerak Vita.", "Uses the phone motion sensor as the Vita motion sensor.");
            case "gyro_pose": return t("Posisi HP saat diam untuk sensor gerak.", "Phone resting position for the motion sensor.");
            case "gyro_sens": return t("Lebih besar berarti sensor gerak lebih cepat bereaksi.", "Larger means the motion sensor reacts faster.");
            case "camera": return t("Pilihan kamera belakang yang dilihat game.", "Rear camera choice the game sees.");
            case "camera_device": return t("Nama kamera. Kosong berarti otomatis.", "Camera name. Empty means automatic.");
            case "hud_display": return t("Menampilkan info performa di atas permainan.", "Shows performance info over the game.");
            case "osd": return t("Pasangan pengaturan Info performa; jangan diubah sendiri.", "Paired with the Performance info setting; do not change alone.");
            case "hud_cpu": return t("Menampilkan baris ini pada info performa.", "Shows this row in the performance info.");
            case "hud_gpu": return t("Menampilkan baris ini pada info performa.", "Shows this row in the performance info.");
            case "hud_power": return t("Menampilkan baris ini pada info performa.", "Shows this row in the performance info.");
            case "hud_fps": return t("Menampilkan baris ini pada info performa.", "Shows this row in the performance info.");
            case "hud_graph": return t("Menampilkan baris ini pada info performa.", "Shows this row in the performance info.");
            case "hud_ram": return t("Menampilkan baris ini pada info performa.", "Shows this row in the performance info.");
            case "hud_tmp": return t("Menampilkan baris ini pada info performa.", "Shows this row in the performance info.");
            case "hud_perf_layout": return t("Info performa tampil tegak atau mendatar.", "Performance info shown upright or sideways.");
            case "hud_x": return t("Posisi info performa di layar.", "Performance info position on screen.");
            case "hud_y": return t("Posisi info performa di layar.", "Performance info position on screen.");
            case "hud_scale_w": return t("Ukuran info performa.", "Performance info size.");
            case "hud_scale_h": return t("Ukuran info performa.", "Performance info size.");
            case "hud_opacity": return t("Kepekatan tulisan dan grafik info performa.", "Opacity of performance info text and graph.");
            case "hud_background": return t("Latar gelap di belakang info performa.", "Dark background behind the performance info.");
            case "hud_bg_opacity": return t("Kepekatan latar info performa.", "Performance info background opacity.");
            case "perf_log": return t("Mencatat performa tiap detik untuk diagnosis. Default mati.", "Records performance every second for diagnosis. Default off.");
            case "freq_test": return t("Membantu menjaga kecepatan saat bermain. Bisa membuat HP lebih panas dan baterai lebih cepat habis. Default mati; berlaku Main berikutnya.", "Helps keep speed up while playing. Can make the phone hotter and drain the battery faster. Default off; applies next Play.");
            case "adpf": return t("Auto ON di Android 12 ke atas; bisa dimatikan. Memberi tahu Android saat frame terlambat supaya kecepatan CPU bisa naik. Berlaku Main berikutnya.", "Auto on on Android 12 and up; can be turned off. Tells Android when frames run late so CPU speed can rise. Applies next Play.");
            case "mob_res_pct": return t("Slider 10-100%. 100% penuh (default). Makin kecil makin ringan tapi mob biasa + garis tepinya makin buram; 10% sangat buram. Karakter utama, bos, dan playable tetap resolusi utama.", "Slider 10-100%. 100% is full (default). Lower is lighter but ordinary mobs + their outline get blurrier; 10% is very blurry. Main characters, bosses and playable characters stay full.");
            case "mob_low": return t("Pengaturan lama, mengikuti slider Resolusi mob.", "Legacy setting, follows the Mob resolution slider.");
            case "mob_low_pct": return t("Berapa banyak garis tepi musuh biasa yang dihilangkan saat kualitas musuh rendah nyala.", "How many ordinary-enemy outlines are removed while low enemy quality is on.");
            case "diag_hitch": return t("Mencatat penyebab frame lambat untuk Kirim log. Default mati; bisa membuat permainan lebih berat.", "Records slow-frame causes for Send log. Default off; can make play heavier.");
            case "cheat_hp": return t("HP diisi penuh selama masih hidup. Default mati; simpan salinan save dulu.", "HP is refilled while alive. Default off; keep a copy of your saves first.");
            case "cheat_sp": return t("SP tetap penuh. Default mati.", "SP stays full. Default off.");
            case "cheat_zeni": return t("Zeni ditahan di jumlah maksimum. Default mati; simpan salinan save dulu.", "Zeni is held at the maximum. Default off; keep a copy of your saves first.");
            case "menu_lang": return t("Bahasa menu setting di dalam game saja.", "In-game settings menu language only.");
            case "miyabi_body_normal": return t("Memilih badan Miyabi atau Ikaruga untuk kostum Normal.", "Chooses the Miyabi or Ikaruga body for Normal costumes.");
            case "miyabi_body_transform": return t("Memilih badan Miyabi atau Ikaruga saat transformasi.", "Chooses the Miyabi or Ikaruga body when transformed.");
            case "yoruichi_body": return t("Memilih badan Yoruichi atau Ryofu asli untuk dress Ryofu.", "Chooses the Yoruichi or original Ryofu body for Ryofu's dress.");
            default: return "";
        }
    }

    /* Nama tab + nilai pilihan ditampilkan mengikuti bahasa UI; nilai
     * yang disimpan di settings.ini tidak berubah. */
    private String tabLabel(String tab) {
        switch (tab) {
            case "Display": return t("Tampilan", "Display");
            case "Game": return "Game";
            case "Controls": return t("Kontrol", "Controls");
            case "Performance": return t("Performa", "Performance");
            default: return tab;
        }
    }
    private String choiceLabel(String v) {
        switch (v) {
            case "auto": return t("Otomatis", "Auto");
            case "on": return t("Nyala", "On");
            case "off": return t("Mati", "Off");
            case "standard": return t("Standar", "Standard");
            case "compact": return t("Ringkas", "Compact");
            case "wide": return t("Lebar", "Wide");
            case "upright": return t("Tegak", "Upright");
            case "flat": return t("Datar", "Flat");
            case "light": return t("Terang (lampu)", "Light (lamp)");
            case "dark": return t("Gelap", "Dark");
            case "fit": return t("Pas", "Fit");
            case "stretch": return t("Regang", "Stretch");
            case "fill": return t("Isi", "Fill");
            case "native": return t("Asli 16:9", "Original 16:9");
            case "window": return t("Layar penuh lebih lebar", "Full screen, wider");
            case "16:10": return t("16:10 lebih lebar", "16:10 wider");
            case "3:2": return t("3:2 lebih lebar", "3:2 wider");
            case "21:9": return t("21:9 lebih lebar", "21:9 wider");
            case "32:9": return t("32:9 lebih lebar", "32:9 wider");
            case "frame": return t("Tengah", "Centred");
            case "edges": return t("Tepi layar", "Screen edges");
            case "full": return t("Layar penuh", "Full screen");
            case "fixed": return t("Tetap", "Fixed");
            case "radius": return "Radius";
            case "free": return t("Bebas", "Free");
            case "right": return t("Sisi kanan saja", "Right side only");
            case "emulator": return "Emulator";
            case "macro": return "Macro";
            case "mobile": return "Mobile";
            case "triggers": return t("Trigger (L2/R2)", "Triggers (L2/R2)");
            case "bumpers": return t("Bumper (L1/R1)", "Bumpers (L1/R1)");
            case "webcam": return t("Kamera asli", "Real camera");
            case "vsync": return t("Selaras layar", "Screen-synced");
            case "mailbox": return t("Frame terbaru", "Latest frame");
            case "immediate": return t("Langsung", "Immediate");
            case "en": return "English";
            case "id": return "Indonesia";
            case "de": return "Deutsch";
            default: return v;
        }
    }

    /* v81: human value labels everywhere -- never raw 0/1/pas as the
     * primary UI. Used by value pills, choice dialogs and slider text. */
    private String numLabel(double v, String suffix) {
        String n = SettingsStore.formatFloat(Math.round(v * 100.0) / 100.0);
        if (t("id", "en").equals("id")) n = n.replace('.', ',');
        return n + suffix;
    }

    private String formatSettingValue(SettingsStore.Def def, String v) {
        if (def.type == SettingsStore.Type.BOOL)
            return "1".equals(v) ? t("Nyala", "On") : t("Mati", "Off");
        if (v == null || v.isEmpty()) return t("Default", "Default");
        if (def.type == SettingsStore.Type.CHOICE) {
            if ("hud_layout".equals(def.key) && "stretch".equals(v))
                return t("Diregangkan", "Stretched");
            if ("game_lang".equals(def.key)) return choiceLabel(v) == v ? v : choiceLabel(v);
            return choiceLabel(v);
        }
        double d;
        try { d = Double.parseDouble(v); } catch (Exception e) { return v; }
        int i = (int) Math.round(d);
        switch (def.key) {
            case "render_scale_mode": return i == 0 ? t("Full", "Full") : t("Smart", "Smart");
            case "post_aa": return i == 0 ? t("Mati", "Off") : i == 1 ? t("Halus", "Smooth") : t("Halus cepat", "Fast smooth");
            case "smart_mode":
                return i == 0 ? t("Standar", "Standard") : i == 1 ? t("Cerah", "Vivid")
                        : i == 2 ? t("Sinematik", "Cinematic") : t("Kustom", "Custom");
            case "effects_mode":
                return i == 0 ? t("Penuh", "Full") : i == 1 ? t("Dikurangi", "Reduced") : t("Mati", "Off");
            case "shadow_mode":
                return i == 0 ? t("Asli", "Original") : i == 1 ? t("Setengah", "Half") : t("Mati", "Off");
            case "sub3d_scale":
                return i == 0 ? t("1x (mati)", "1x (off)") : i == 1 ? t("3D 0,75x", "3D 0.75x") : t("3D 0,5x", "3D 0.5x");
            case "shadow_filter":
                return i == 0 ? t("Asli", "Original")
                        : i == 1 ? t("Lembut", "Soft") : t("Lebih lembut", "Softer");
            case "hud_perf_layout": return i == 0 ? t("Tegak", "Vertical") : t("Mendatar", "Horizontal");
            case "controller_layout":
                return i == 0 ? t("Tanya dulu", "Ask first") : i == 1 ? t("Standar", "Standard") : "PS TV";
            case "audio_backend":
                return i == 0 ? "SDL" : "Cubeb";
            case "audio_latency":
                return i == 0 ? t("Cepat", "Fast") : i == 1 ? t("Seimbang", "Balanced") : t("Stabil", "Stable");
            case "thread_mode":
                return i == 0 ? t("Normal", "Normal") : i == 1 ? t("2 inti besar", "2 big cores") : i == 2 ? t("Normal + suara stabil", "Normal + stable sound") : t("Otomatis", "Automatic");
            case "texture_budget_mb": return i + " MB";
            case "frame_rate": { int snapped = i >= 120 ? 120 : i >= 90 ? 90 : i >= 60 ? 60 : i >= 45 ? 45 : 30;
                return snapped >= 90 ? snapped + " FPS (" + t("eksperimental", "experimental") + ")" : snapped + " FPS"; }
            case "framegen": { int rawBase = settingsStore.getInt("frame_rate", 30);
                int base = rawBase >= 120 ? 120 : rawBase >= 90 ? 90 : rawBase >= 60 ? 60 : rawBase >= 45 ? 45 : 30;
                if (i == 150) return base == 30 ? "1,5\u00d7 (30\u219245)" : "1,5\u00d7 (" + t("tidak dipakai di ", "not used at ") + base + " FPS)";
                if (i == 200) return (base == 30 || base == 45 || base == 60)
                        ? "2\u00d7 (" + base + "\u2192" + (base * 2) + ")"
                        : "2\u00d7 (" + t("tidak dipakai di ", "not used at ") + base + " FPS)";
                if (i == 1) return base == 30 ? "2\u00d7 (30\u219260)" : "2\u00d7 (" + t("tidak dipakai di ", "not used at ") + base + " FPS)";
                return t("Mati", "Off"); }
            case "anisotropy": return i + "\u00d7";
            case "render_scale": case "effect_scale": case "osb_size":
            case "stick_l_sens": case "stick_r_sens": case "touch_cursor_speed": case "gyro_sens":
                return numLabel(d, "\u00d7");
            case "hud_opacity": case "hud_bg_opacity": case "osb_alpha": case "volume":
            case "stick_l_dead": case "stick_r_dead":
                return Math.round(d * 100) + "%";
            case "hud_scale_w": case "hud_scale_h":
                return Math.round(d * 100) + "%";
            case "hud_x": case "hud_y":
                return Math.round(d * 100) + "%";
            case "camera_sens":
            case "smart_sat": case "smart_sharp": case "smart_contrast": case "smart_bright":
                return Math.round(d) + "%";
            case "mob_res_pct": return i >= 100 ? t("100% (penuh)", "100% (full)") : i + "%";
            case "mob_low_pct": return i + "%";
            case "macro_step_delay_ms": return Math.round(d) + " ms";
            case "sharpen":
                return d <= 0 ? t("Mati", "Off") : numLabel(d, "");
            default:
                return def.type == SettingsStore.Type.INT
                        ? Integer.toString(i) : numLabel(d, "");
        }
    }

    private String settingValueLabel(SettingsStore.Def def) {
        /* vc217: belum ada mob_res_pct tersimpan -> tampilkan nilai
         * efektif legacy mob_low (50%/100%), bukan default katalog. */
        if ("mob_res_pct".equals(def.key))
            return formatSettingValue(def, Integer.toString(settingsStore.mobResPct()));
        return formatSettingValue(def, settingsStore.get(def.key));
    }

    /* Group headings per tab (shared renderer): every catalogue screen
     * gets the same grouped-card treatment, no rows removed. */
    /* Kategori grup: urutan tampil tetap, jadi tiap grup muncul sekali
     * (termasuk Diagnostik) dan Kecepatan frame (FPS) tepat di samping
     * Frame tambahan. Key/nilai tidak berubah. */
    private int settingGroupCategory(String key) {
        switch (key) {
            case "render_scale": case "render_scale_mode": case "effect_scale": case "sub3d_scale":
            case "lean_present": case "post_fast": case "present_pacing":
                return 0;
            case "aspect": case "aspect_ratio": case "hud_layout": case "present_mode":
                return 1;
            case "post_aa": case "sharpen":
                return 2;
            case "smart_enhance": case "smart_mode":
            case "smart_sat": case "smart_sharp": case "smart_contrast": case "smart_bright":
                return 3;
            case "anisotropy": case "shadow_filter": case "effects_mode": case "shadow_mode": case "mob_res_pct": case "mob_low": case "mob_low_pct":
                return 4;
            case "dlc_patch_costume": case "game_lang": case "menu_lang": case "volume": case "audio_backend": case "audio_latency": case "controller_layout":
                return 5;
            case "osb": case "osb_size": case "osb_alpha": case "osb_layout_preset":
            case "osb_touch_mode": case "osb_labels": case "osb_mobile_dpad": case "osb_edit":
            case "vita_touch": case "osb_vibrate": case "macro_step_delay_ms":
                return 6;
            case "stick_l_sens": case "stick_l_dead": case "stick_r_sens": case "stick_r_dead":
            case "camera_sens": case "camera_area": case "analog_follow":
            case "pad_device": case "shoulder_buttons": case "touch_cursor_speed":
                return 7;
            case "gyro": case "gyro_pose": case "gyro_sens": case "camera": case "camera_device":
                return 8;
            case "frame_rate": case "framegen": case "freq_test": case "adpf": case "mapped_cache":
            case "texture_budget_mb": case "thread_mode": case "shader_prep":
                return 9;
            case "hud_display": case "osd": case "hud_cpu": case "hud_gpu": case "hud_power":
            case "hud_fps": case "hud_graph": case "hud_ram": case "hud_tmp":
                return 10;
            case "hud_perf_layout": case "hud_x": case "hud_y": case "hud_scale_w": case "hud_scale_h":
                return 11;
            case "hud_opacity": case "hud_background": case "hud_bg_opacity":
                return 12;
            case "perf_log": case "diag_hitch":
                return 13;
            default:
                return 14;
        }
    }

    private int settingOrderRank(String key) {
        int sub;
        switch (key) {
            case "frame_rate": sub = 0; break;
            case "framegen": sub = 1; break;
            case "freq_test": sub = 2; break;
            case "adpf": sub = 7; break;
            case "mapped_cache": sub = 3; break;
            case "texture_budget_mb": sub = 4; break;
            case "thread_mode": sub = 5; break;
            case "shader_prep": sub = 6; break;
            case "perf_log": sub = 0; break;
            case "diag_hitch": sub = 1; break;
            default: sub = 50; break;
        }
        return settingGroupCategory(key) * 100 + sub;
    }

    private String settingGroup(String tab, String key) {
        switch (settingGroupCategory(key)) {
            case 0: return t("Resolusi", "Resolution");
            case 1: return t("Layar", "Screen");
            case 2: return t("Gambar & filter", "Picture & filters");
            case 3: return t("Filter layar", "Screen filter");
            case 4: return t("Efek, bayangan & tekstur", "Effects, shadow & textures");
            case 5: return t("Game", "Game");
            case 6: return t("Tombol layar & sentuh", "On-screen buttons & touch");
            case 7: return t("Analog, kamera & stik", "Sticks, camera & gamepad");
            case 8: return t("Sensor & kamera", "Sensors & camera");
            case 9: return t("Kecepatan", "Speed");
            case 10: return t("Tampilkan info performa", "Show performance info");
            case 11: return t("Posisi & ukuran info", "Info position & size");
            case 12: return t("Tampilan info", "Info appearance");
            case 13: return t("Diagnosis", "Diagnostics");
            default: return tabLabel(tab);
        }
    }

    /* v49 macro kustom di launcher (dulu hanya di menu dalam game, yang
     * baris kombinasinya terpotong kanan tanpa bisa geser samping):
     * mode + slot M1-M8 + 12 chip kombinasi Vita dalam grid berbobot
     * sama (wrap per baris, tidak pernah melewati lebar dialog), isi
     * dialog scroll vertikal. Nilai sama persis dengan in-game:
     * osb_macro_<mode>_custom0..7 = bit hex mask 0xF3F9, kosong = mati. */
    private static final String[] MACRO_BUTTON_NAMES = {
            "L", "R", "Square", "Triangle", "Circle", "Cross",
            "Up", "Down", "Left", "Right", "Select", "Start"};
    private static final int[] MACRO_BUTTON_BITS = {
            0x100, 0x200, 0x8000, 0x1000, 0x2000, 0x4000,
            0x10, 0x40, 0x80, 0x20, 0x1, 0x8};

    private int macroBits(String mode, int slot) {
        String v = settingsStore.get("osb_macro_" + mode + "_custom" + slot);
        if (v == null || v.trim().isEmpty()) return 0;
        try { return Integer.parseInt(v.trim(), 16) & 0xF3F9; }
        catch (NumberFormatException e) { return 0; }
    }

    /* Dibaca onDraw (subtitle kartu): cache saja, jangan IO file per frame.
     * Diperbarui di onResume, saat panel Controls dibuka, dan sesudah
     * tulisan macro selesai. */
    private void refreshMacroSummaryCache() {
        if (settingsStore == null) return;
        String mode = settingsStore.get("osb_touch_mode");
        if (mode == null || mode.isEmpty()) mode = "emulator";
        int active = 0;
        for (int i = 0; i < 8; i++) if (macroBits(mode, i) != 0) active++;
        macroSummaryCache = mode + " · " + active + "/8";
    }
    private String macroSummaryLabel() { return macroSummaryCache; }

    private String macroComboLabel(int bits) {
        if (bits == 0) return t("mati", "off");
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < MACRO_BUTTON_NAMES.length; i++) {
            if ((bits & MACRO_BUTTON_BITS[i]) == 0) continue;
            if (sb.length() > 0) sb.append(" + ");
            sb.append(MACRO_BUTTON_NAMES[i]);
        }
        return sb.toString();
    }

    /* Chip grid: kolom berbobot sama, teks membungkus di dalam chip,
     * minWidth 0 -- tidak ada chip yang bisa mendorong baris keluar
     * lebar dialog (penyebab terpotong kanan di menu lama). */
    private Button macroChip(String text, float density) {
        Button b = new Button(this);
        b.setText(text);
        b.setSingleLine(false);
        b.setMinWidth(0);
        b.setMinimumWidth(0);
        b.setTextSize(14);
        int px = Math.round(6 * density), py = Math.round(8 * density);
        b.setPadding(px, py, px, py);
        return b;
    }

    private void styleMacroChip(Button b, boolean on, float density) {
        styleValuePill(b, on, density);
    }

    private void addChipGrid(LinearLayout box, java.util.List<Button> chips,
                             int cols, float density) {
        int gap = Math.round(6 * density);
        for (int i = 0; i < chips.size(); i += cols) {
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setLayoutParams(new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT));
            for (int j = 0; j < cols; j++) {
                View cell;
                if (i + j < chips.size()) cell = chips.get(i + j);
                else cell = new View(this);   // pengisi: kolom tetap sejajar
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                        0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
                lp.setMargins(j == 0 ? 0 : gap, gap / 2, 0, gap / 2);
                cell.setLayoutParams(lp);
                row.addView(cell);
            }
            box.addView(row);
        }
    }

    private void addMacroEditor(LinearLayout box, float density) {
        if (macroEditMode == null) {
            macroEditMode = settingsStore.get("osb_touch_mode");
            if (macroEditMode == null || macroEditMode.isEmpty())
                macroEditMode = "emulator";
        }
        TextView title = new TextView(this);
        title.setText(t("Macro kustom (kombinasi tombol)", "Custom macros (button combinations)"));
        title.setTextSize(17);
        title.setTextColor(INK);
        title.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        box.addView(title);
        TextView help = new TextView(this);
        help.setText(t("Pilih mode dan slot M1-M8, lalu ketuk tombol Vita yang "
                        + "ditekan bersamaan. Slot kosong = tombol macro tidak tampil. "
                        + "Posisi/ukuran/kepekatan/tulisan diatur sambil bermain (edit posisi). "
                        + "Frantic/Aerial bawaan berurutan (R dulu, lalu Triangle/Circle); "
                        + "jedanya setting Jeda macro di daftar Kontrol di bawah (bawaan 300 ms).",
                "Pick a mode and slot M1-M8, then tap the Vita buttons pressed "
                        + "together. An empty slot shows no macro button. "
                        + "Position/size/opacity/label are set while playing (edit positions). "
                        + "Built-in Frantic/Aerial are sequential (R first, then Triangle/Circle); "
                        + "the gap is the Macro delay setting in the Controls list below (default 300 ms)."));
        help.setTextColor(INK_DIM);
        help.setTextSize(13);
        box.addView(help);
        TextView summary = new TextView(this);
        summary.setTextColor(Color.rgb(255, 214, 150));
        /* Cache lokal bit per mode+slot: tulisan antre async, tampilan dan
         * toggle berikutnya harus memakai nilai terakhir yang dipilih. */
        java.util.Map<String, Integer> localBits = new HashMap<>();
        for (String mode : SettingsStore.OSB_MODES)
            for (int i = 0; i < 8; i++)
                localBits.put(mode + "/" + i, macroBits(mode, i));
        java.util.function.BiFunction<String, Integer, Integer> bitsFor =
                (mode, slot) -> {
                    Integer v = localBits.get(mode + "/" + slot);
                    return v != null ? v : macroBits(mode, slot);
                };
        summary.setPadding(0, Math.round(6 * density), 0, Math.round(2 * density));
        java.util.List<Button> modeChips = new ArrayList<>();
        java.util.List<Button> slotChips = new ArrayList<>();
        java.util.List<Button> comboChips = new ArrayList<>();
        Runnable[] refresh = new Runnable[1];
        for (String mode : SettingsStore.OSB_MODES) {
            Button chip = macroChip(mode, density);
            chip.setOnClickListener(v -> { macroEditMode = mode; refresh[0].run(); });
            modeChips.add(chip);
        }
        for (int i = 0; i < 8; i++) {
            final int slot = i;
            Button chip = macroChip("M" + (i + 1), density);
            chip.setOnClickListener(v -> { macroEditSlot = slot; refresh[0].run(); });
            slotChips.add(chip);
        }
        for (int i = 0; i < MACRO_BUTTON_NAMES.length; i++) {
            final int bit = MACRO_BUTTON_BITS[i];
            Button chip = macroChip(MACRO_BUTTON_NAMES[i], density);
            chip.setOnClickListener(v -> {
                int bits = bitsFor.apply(macroEditMode, macroEditSlot) ^ bit;
                localBits.put(macroEditMode + "/" + macroEditSlot, bits);
                writeMacroSetting("osb_macro_" + macroEditMode + "_custom" + macroEditSlot,
                        bits == 0 ? "" : Integer.toHexString(bits));
                refresh[0].run();
            });
            comboChips.add(chip);
        }
        Button add = macroChip(t("Tambah macro", "Add macro"), density);
        add.setOnClickListener(v -> {
            for (int i = 0; i < 8; i++) {
                if (bitsFor.apply(macroEditMode, i) == 0) {
                    macroEditSlot = i;
                    localBits.put(macroEditMode + "/" + i, 0x100);
                    writeMacroSetting("osb_macro_" + macroEditMode + "_custom" + i, "100");
                    break;
                }
            }
            refresh[0].run();
        });
        Button remove = macroChip(t("Hapus slot ini", "Remove this slot"), density);
        remove.setOnClickListener(v -> {
            localBits.put(macroEditMode + "/" + macroEditSlot, 0);
            writeMacroSetting("osb_macro_" + macroEditMode + "_custom" + macroEditSlot, "");
            refresh[0].run();
        });
        refresh[0] = () -> {
            int bits = bitsFor.apply(macroEditMode, macroEditSlot);
            for (int i = 0; i < modeChips.size(); i++)
                styleMacroChip(modeChips.get(i),
                        SettingsStore.OSB_MODES[i].equals(macroEditMode), density);
            for (int i = 0; i < slotChips.size(); i++) {
                int b = bitsFor.apply(macroEditMode, i);
                slotChips.get(i).setText("M" + (i + 1) + (b != 0 ? " ✓" : ""));
                styleMacroChip(slotChips.get(i), i == macroEditSlot, density);
            }
            for (int i = 0; i < comboChips.size(); i++) {
                boolean on = (bits & MACRO_BUTTON_BITS[i]) != 0;
                comboChips.get(i).setText((on ? "✓ " : "") + MACRO_BUTTON_NAMES[i]);
                styleMacroChip(comboChips.get(i), on, density);
            }
            styleMacroChip(add, false, density);
            styleMacroChip(remove, false, density);
            summary.setText(macroEditMode + " · M" + (macroEditSlot + 1)
                    + ": " + macroComboLabel(bits));
        };
        addChipGrid(box, modeChips, 3, density);
        addChipGrid(box, slotChips, 4, density);
        box.addView(summary);
        addChipGrid(box, comboChips, 4, density);
        java.util.List<Button> actions = new ArrayList<>();
        actions.add(add); actions.add(remove);
        addChipGrid(box, actions, 2, density);
        refresh[0].run();
        TextView divider = new TextView(this);
        divider.setText(t("SETTING KONTROL LAIN", "OTHER CONTROL SETTINGS"));
        divider.setTextColor(GOLD);
        divider.setTextSize(12);
        divider.setLetterSpacing(0.12f);
        divider.setPadding(0, Math.round(10 * density), 0, Math.round(4 * density));
        box.addView(divider);
    }

    /* v194: reset semua setting in-game (dulu tombol tab Help, sekarang
     * baris BAHASA). Konfirmasi + resetAll yang sama persis; save game
     * dan identitas tidak dihapus. */
    private void confirmResetAllSettings() {
        showStyled(new AlertDialog.Builder(this)
                .setTitle(t("Reset semua setting?", "Reset all settings?"))
                .setMessage(t("Semua setting in-game kembali ke default. Save game dan identitas tidak dihapus.",
                        "All in-game settings return to defaults. Game saves and identity are not deleted."))
                .setPositiveButton("Reset", (d, w) -> writeSettingAsync(() -> settingsStore.resetAll()))
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private void showTabSettings(String tab) {
        if (busy || settingsStore == null) return;
        float density = getResources().getDisplayMetrics().density;
        int pad = Math.round(14 * density);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(pad, Math.round(6 * density), pad, Math.round(14 * density));
        box.setLayoutParams(new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT,
                ScrollView.LayoutParams.WRAP_CONTENT));
        /* Header tab pill tetap di atas (di luar scroll, lihat bawah) +
         * subtitle/chip, lalu baris ringkas berkelompok. Key/persistensi/
         * sinkron dua arah sama seperti sebelumnya. */
        /* v111: no settings header/logo here (v108 had none) */
        TextView note = new TextView(this);
        note.setText(t("Sama seperti dalam game, tersinkron. Dari sini berlaku Main berikutnya.",
                "Same as in game, synced. From here it applies next Play."));
        note.setTextColor(INK_DIM);
        note.setTextSize(12);
        note.setPadding(0, 0, 0, Math.round(8 * density));
        box.addView(note);
        LinearLayout chips = new LinearLayout(this);
        chips.setOrientation(LinearLayout.HORIZONTAL);
        chips.addView(chip(t("Preset: ", "Preset: ") + presetLabel(), density));
        TextView spacer = new TextView(this);
        spacer.setLayoutParams(new LinearLayout.LayoutParams(Math.round(8 * density), 1));
        chips.addView(spacer);
        chips.addView(chip(t("Main berikutnya", "Next Play"), density));
        box.addView(chips);
        /* Macro di atas: langsung terlihat tanpa scroll jauh, grid-nya
         * wrap di dalam lebar dialog (tidak terpotong kanan). */
        if ("Controls".equals(tab)) {
            Button legend = new Button(this);
            legend.setText(t("Tombol Mobile", "Control mobile"));
            legend.setSingleLine(false);
            legend.setMinWidth(0);
            legend.setMinimumWidth(0);
            styleValuePill(legend, false, density);
            LinearLayout.LayoutParams llp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT);
            llp.setMargins(0, Math.round(12 * density), 0, Math.round(2 * density));
            legend.setLayoutParams(llp);
            legend.setOnClickListener(v -> showControlLegend(false));
            box.addView(legend);
            addMacroEditor(box, density);
        }
        if ("Display".equals(tab) || "Performance".equals(tab)) {
            /* Reset ke Lowest: menerapkan ulang default Lowest sekali,
             * menimpa pilihan individual terkait Lowest (label jelas). */
            Button resetLowest = new Button(this);
            resetLowest.setText(t("Reset ke Paling ringan (terapkan ulang defaultnya)",
                    "Reset to Lowest (reapply Lowest defaults)"));
            resetLowest.setSingleLine(false);
            resetLowest.setMinWidth(0);
            resetLowest.setMinimumWidth(0);
            styleValuePill(resetLowest, "lowest".equals(presetValue()), density);
            LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT);
            rlp.setMargins(0, Math.round(12 * density), 0, Math.round(2 * density));
            resetLowest.setLayoutParams(rlp);
            resetLowest.setOnClickListener(v -> confirmApplyLowest());
            box.addView(resetLowest);
            TextView rh = new TextView(this);
            rh.setText(t("Memilih Paling ringan hanya menulis default sekali; sesudah itu tiap item bisa diubah satu-satu dan tidak ditimpa saat Main. Reset ini menimpa lagi pilihan terkait Paling ringan.",
                    "Selecting Lowest only writes defaults once; afterwards each item can be changed individually and is not overwritten on Play. This reset overwrites those individual choices again."));
            rh.setTextColor(INK_DIM);
            rh.setTextSize(12);
            rh.setPadding(Math.round(4 * density), Math.round(4 * density), Math.round(4 * density), 0);
            box.addView(rh);
        }
        java.util.Set<String> shadowed = SettingsStore.presetShadowedKeys(presetValue());
        int valueMaxW = Math.round(getResources().getDisplayMetrics().widthPixels * 0.30f);
        String lastGroup = null;
        LinearLayout groupBox = box;   /* v146: grup collapsible buka/tutup seperti MODS/Free Battle */
        java.util.List<SettingsStore.Def> tabDefs = new ArrayList<>(SettingsStore.byTab(tab));
        tabDefs.sort((a, b) -> Integer.compare(settingOrderRank(a.key), settingOrderRank(b.key)));
        for (SettingsStore.Def def : tabDefs) {
            if (HIDDEN_SETTINGS.contains(def.key)) continue;   /* v109 simplified: rare/duplicate rows hidden, values kept */
            String group = settingGroup(tab, def.key);
            if (!group.equals(lastGroup)) {
                TextView heading = groupHeading(group + "  \u25b8", density);
                LinearLayout inner = new LinearLayout(this);
                inner.setOrientation(LinearLayout.VERTICAL);
                inner.setVisibility(android.view.View.GONE);   /* default tertutup */
                heading.setOnClickListener(v -> {
                    boolean open = inner.getVisibility() != android.view.View.VISIBLE;
                    inner.setVisibility(open ? android.view.View.VISIBLE : android.view.View.GONE);
                    heading.setText((group + (open ? "  \u25be" : "  \u25b8"))
                            .toUpperCase(java.util.Locale.ROOT));
                });
                box.addView(heading);
                box.addView(inner);
                groupBox = inner;
                lastGroup = group;
            }
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setBackground(glassCard(density, shadowed.contains(def.key)));
            int rp = Math.round(10 * density);
            row.setPadding(rp, Math.round(6 * density), rp, Math.round(6 * density));
            LinearLayout.LayoutParams rowLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT);
            rowLp.setMargins(0, Math.round(2 * density), 0, Math.round(2 * density));
            row.setLayoutParams(rowLp);
            LinearLayout labelCol = new LinearLayout(this);
            labelCol.setOrientation(LinearLayout.VERTICAL);
            labelCol.setLayoutParams(new LinearLayout.LayoutParams(0,
                    LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
            labelCol.setPadding(0, 0, pad / 2, 0);
            TextView label = new TextView(this);
            String suffix = shadowed.contains(def.key)
                    ? t("  (ditimpa preset " + presetLabel() + " saat Main)",
                        "  (overridden by the " + presetLabel() + " preset on Play)") : "";
            label.setText(settingLabel(def.key) + suffix);
            label.setTextColor(INK);
            label.setTextSize(14);
            label.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
            label.setMinWidth(0);
            labelCol.addView(label);
            String helpText = settingHelp(def.key);
            if (!helpText.isEmpty()) {
                TextView help = new TextView(this);
                help.setText(helpText);
                help.setTextSize(12);
                help.setTextColor(INK_DIM);
                help.setMinWidth(0);
                labelCol.addView(help);
            }
            LinearLayout chipRow = new LinearLayout(this);
            chipRow.setOrientation(LinearLayout.HORIZONTAL);
            chipRow.setPadding(0, Math.round(3 * density), 0, 0);
            chipRow.addView(chip(timingLabel(def), density));
            labelCol.addView(chipRow);
            Button value = new Button(this);
            value.setText("< " + settingValueLabel(def) + " >");   /* v109 J-Stars row shape */
            value.setSingleLine(false);
            value.setMinWidth(0);
            value.setMinimumWidth(0);
            value.setMaxWidth(valueMaxW);
            value.setLayoutParams(new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT));
            styleValuePill(value,
                    def.type == SettingsStore.Type.BOOL && "1".equals(settingsStore.get(def.key)),
                    density);
            value.setOnClickListener(v -> editSetting(def, value));
            row.addView(labelCol);
            row.addView(value);
            groupBox.addView(row);
        }
        if ("Controls".equals(tab)) {
            for (String mode : SettingsStore.OSB_MODES) {
                String[] resetLabels = {
                        t("Reset posisi tombol (", "Reset button positions (") + mode + ")",
                        t("Reset ukuran tombol (", "Reset button sizes (") + mode + ")",
                        t("Reset kepekatan tombol (", "Reset button opacity (") + mode + ")"};
                String[] resetPrefixes = {
                        "osb_pos_" + mode + "_", "osb_scale_" + mode + "_",
                        "osb_alpha_" + mode + "_"};
                for (int i = 0; i < resetLabels.length; i++) {
                    final String prefix = resetPrefixes[i];
                    Button reset = new Button(this);
                    reset.setText(resetLabels[i]);
                    reset.setSingleLine(false);
                    reset.setMinWidth(0);
                    reset.setMinimumWidth(0);
                    reset.setLayoutParams(new LinearLayout.LayoutParams(
                            LinearLayout.LayoutParams.MATCH_PARENT,
                            LinearLayout.LayoutParams.WRAP_CONTENT));
                    styleValuePill(reset, false, density);
                    reset.setOnClickListener(v -> writeSettingAsync(
                            () -> settingsStore.resetPrefixed(prefix)));
                    box.addView(reset);
                }
            }
            TextView hint = new TextView(this);
            hint.setText(t("Posisi/ukuran/kepekatan/tulisan per tombol diatur sambil bermain "
                            + "(edit posisi di dalam game); hasilnya tersimpan di file yang sama.",
                    "Per-button position/size/opacity/label are set while playing "
                            + "(edit positions in game); results are saved to the same file."));
            box.addView(hint);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setSmoothScrollingEnabled(true);
        scroll.setVerticalScrollBarEnabled(true);
        scroll.setScrollbarFadingEnabled(false);   /* v80: scroll selalu terlihat */
        scroll.addView(box);
        /* Tab pill seperti in-game, tetap terlihat saat daftar di-scroll:
         * Tampilan/Game/Kontrol/Performa (ID) atau Display/Game/
         * Controls/Performance (EN); Help dihapus v194. Tab aktif amber; ketuk tab lain
         * menutup dialog ini lalu membuka tab itu (setting sama persis).
         * Lebar berbobot sama + minWidth 0: aman 1600x720 s.d. 2400x1080. */
        final AlertDialog[] holder = new AlertDialog[1];
        LinearLayout tabBar = new LinearLayout(this);
        tabBar.setOrientation(LinearLayout.HORIZONTAL);
        tabBar.setPadding(pad, Math.round(8 * density), pad, Math.round(4 * density));
        for (String other : new String[] {"Display", "Performance", "Game", "Controls"}) {   /* v194: pill Help dihapus, menu_lang+reset di BAHASA */
            Button tabButton = new Button(this);
            tabButton.setText(tabLabel(other));
            tabButton.setSingleLine(true);
            tabButton.setMinWidth(0);
            tabButton.setMinimumWidth(0);
            styleValuePill(tabButton, other.equals(tab), density);
            LinearLayout.LayoutParams tp = new LinearLayout.LayoutParams(
                    0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
            tp.setMargins(Math.round(3 * density), 0, Math.round(3 * density), 0);
            tabButton.setLayoutParams(tp);
            tabButton.setOnClickListener(v -> {
                if (other.equals(tab)) return;
                if (holder[0] != null) holder[0].dismiss();
                showTabSettings(other);
            });
            tabBar.addView(tabButton);
        }
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.addView(tabBar);
        scroll.setLayoutParams(new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
        root.addView(scroll);
        /* Lebar 92% + tinggi 92% layar landscape: tab bar + tombol Done
         * selalu terlihat, sisanya scroll vertikal. */
        AlertDialog dialog = showStyled(new AlertDialog.Builder(this)
                .setTitle(tabLabel(tab) + t(" (setting dalam game)", " (in-game settings)"))
                .setView(root)
                .setPositiveButton(t("Selesai", "Done"), (d, w) -> menu.refresh()), 0.92f);
        holder[0] = dialog;
        Window window = dialog.getWindow();
        if (window != null) {
            int width = Math.round(getResources().getDisplayMetrics().widthPixels * 0.92f);
            int height = Math.round(getResources().getDisplayMetrics().heightPixels * 0.92f);
            window.setLayout(width, height);
        }
    }

    private void applySettingValue(SettingsStore.Def def, String value, Button button) {
        if (button != null) {
            button.setText("< " + formatSettingValue(def, value) + " >");
            styleValuePill(button,
                    def.type == SettingsStore.Type.BOOL && "1".equals(value),
                    getResources().getDisplayMetrics().density);
        }
        writeSettingAsync(() -> {
            switch (def.key) {
                case "hud_display":
                    settingsStore.exportHudChoice(this, "1".equals(value));
                    break;
                case "smart_mode":
                    settingsStore.applySmartMode(Integer.parseInt(value));
                    break;
                case "smart_sat": case "smart_sharp":
                case "smart_contrast": case "smart_bright":
                    settingsStore.set(def.key, value);
                    settingsStore.setInt("smart_mode", 3);
                    break;
                case "render_scale": case "render_scale_mode": {
                    settingsStore.set(def.key, value);
                    String r = settingsStore.importRenderChoice(this);
                    if (r == null) { /* skala 3x-6x: pref tidak mewakili, nilai ini tetap */ }
                    break;
                }
                case "shadow_filter":
                    settingsStore.set(def.key, value);
                    settingsStore.importShadowChoice(this);
                    break;
                case "aspect_ratio":
                    settingsStore.set(def.key, value);
                    settingsStore.importAspectChoice(this);
                    break;
                default:
                    settingsStore.set(def.key, value);
            }
        });
    }

    private static int snapAniso(double v) {
        int[] allowed = {1, 2, 4, 8, 16};
        int best = 1;
        for (int a : allowed) if (Math.abs(a - v) < Math.abs(best - v)) best = a;
        return best;
    }

    /* Peringatan sebelum menyalakan Mode performa: Batal = tetap mati,
     * tidak ada yang ditulis. Mematikan tidak perlu konfirmasi. */
    private void confirmPerformanceMode(SettingsStore.Def def, Button button) {
        showStyled(new AlertDialog.Builder(this)
                .setTitle(t("Mode performa", "Performance mode"))
                .setMessage(t("Mode performa membantu menjaga kecepatan saat bermain, "
                                + "tetapi HP bisa lebih panas dan baterai lebih cepat habis.\n\n"
                                + "Nyalakan Mode performa?",
                        "Performance mode helps keep speed up while playing, "
                                + "but the phone can get hotter and the battery can drain faster.\n\n"
                                + "Turn on Performance mode?"))
                .setPositiveButton(t("Nyalakan", "Turn on"),
                        (d, w) -> applySettingValue(def, "1", button))
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    /* Peringatan resolusi di atas 2x: Batal = pilihan lama tetap dipakai,
     * tidak ada yang ditulis. */
    private void confirmHighResolution(String label, Runnable apply) {
        showStyled(new AlertDialog.Builder(this)
                .setTitle(t("Resolusi di atas 2x", "Resolution above 2x"))
                .setMessage(t(label + " sangat berat. HP bisa lebih panas, "
                                + "memori yang dipakai lebih besar, dan FPS bisa turun.\n\n"
                                + "Tetap pakai resolusi ini?",
                        label + " is very heavy. The phone can get hotter, "
                                + "more memory is used, and FPS can drop.\n\n"
                                + "Use this resolution anyway?"))
                .setPositiveButton(t("Tetap pakai", "Use anyway"), (d, w) -> apply.run())
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private void editSetting(SettingsStore.Def def, Button button) {
        String current = "mob_res_pct".equals(def.key)
                ? Integer.toString(settingsStore.mobResPct())   /* vc217 legacy fallback */
                : settingsStore.get(def.key);
        if ("freq_test".equals(def.key) && !"1".equals(current)) {
            confirmPerformanceMode(def, button);
            return;
        }
        if ("render_scale".equals(def.key)) {
            /* Pilihan resolusi utama yang sama dengan panel GRAFIK:
             * 1/1,5/2/2,5/3/4/5/6x, tanpa 0,5x/0,75x. Di atas 2x
             * perlu konfirmasi; Batal mempertahankan pilihan lama. */
            String[] values = {"1", "1.5", "2", "2.5", "3", "4", "5", "6"};
            String[] labels = {
                t("1x (default) — 960x544", "1x (default) — 960x544"),
                t("1,5x — 1440x816", "1.5x — 1440x816"),
                "2x — 1920x1080",
                t("2,5x — 2400x1360", "2.5x — 2400x1360"),
                "3x — 2880x1632",
                "4x — 3840x2176",
                "5x — 4800x2720",
                "6x — 5760x3264"
            };
            int checked = -1;
            for (int i = 0; i < values.length; i++)
                if (values[i].equals(current)) checked = i;
            showStyled(new AlertDialog.Builder(this).setTitle(settingLabel(def.key))
                    .setSingleChoiceItems(labels, checked, (d, which) -> {
                        d.dismiss();
                        if (Double.parseDouble(values[which]) > 2)
                            confirmHighResolution(labels[which].split(" —")[0],
                                    () -> applySettingValue(def, values[which], button));
                        else
                            applySettingValue(def, values[which], button);
                    })
                    .setNegativeButton(t("Batal", "Cancel"), null));
            return;
        }
        if (def.type == SettingsStore.Type.BOOL) {
            applySettingValue(def, "1".equals(current) ? "0" : "1", button);
            return;
        }
        if (def.type == SettingsStore.Type.CHOICE && def.choices != null) {
            String[] labels = new String[def.choices.length];
            int checked = -1;
            for (int i = 0; i < def.choices.length; i++) {
                labels[i] = formatSettingValue(def, def.choices[i]);
                if (def.choices[i].equals(current)) checked = i;
            }
            showStyled(new AlertDialog.Builder(this).setTitle(settingLabel(def.key))
                    .setSingleChoiceItems(labels, checked, (d, which) -> {
                        applySettingValue(def, def.choices[which], button);
                        d.dismiss();
                    })
                    .setNegativeButton(t("Batal", "Cancel"), null));
            return;
        }
        if (def.type == SettingsStore.Type.STRING) {
            EditText input = new EditText(this);
            input.setText(current == null ? "" : current);
            input.setSingleLine(true);
            showStyled(new AlertDialog.Builder(this).setTitle(settingLabel(def.key))
                    .setView(input)
                    .setPositiveButton(t("Simpan", "Save"), (d, w) ->
                            applySettingValue(def, input.getText().toString().trim(), button))
                    .setNegativeButton(t("Batal", "Cancel"), null));
            return;
        }
        /* INT/FLOAT: slider dalam rentang katalog. INT kecil (post_aa,
         * anisotropy, frame_rate...) tetap slider langkah 1; anisotropy
         * dibulatkan ke 1/2/4/8/16 dan frame_rate ke 30/45/60/90/120 saat simpan. */
        double min = Double.isNaN(def.min) ? 0 : def.min;
        double max = Double.isNaN(def.max) ? 1 : def.max;
        double cur;
        try { cur = Double.parseDouble(current); } catch (Exception e) { cur = min; }
        final int steps = 200;
        SeekBar seek = new SeekBar(this);
        seek.setMax(steps);
        seek.setProgress((int) Math.round((cur - min) / (max - min) * steps));
        TextView valueText = new TextView(this);
        valueText.setGravity(Gravity.CENTER);
        valueText.setTextSize(22);
        valueText.setTextColor(GOLD);
        valueText.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        seek.setProgressTintList(android.content.res.ColorStateList.valueOf(ACCENT));
        seek.setThumbTintList(android.content.res.ColorStateList.valueOf(GOLD));
        Runnable updateText = () -> {
            double v = min + (max - min) * seek.getProgress() / steps;
            if ("anisotropy".equals(def.key)) v = snapAniso(v);
            if ("frame_rate".equals(def.key)) v = v < 37.5 ? 30 : v < 52.5 ? 45 : v < 75 ? 60 : v < 105 ? 90 : 120;
            if ("effect_scale".equals(def.key)) v = v < 0.625 ? 0.5 : v < 0.875 ? 0.75 : 1.0;
            if ("texture_budget_mb".equals(def.key)) v = Math.round(v / 32.0) * 32;
            if ("mob_res_pct".equals(def.key)) v = Math.max(10, Math.min(100, Math.round(v / 5.0) * 5));   /* vc217 slider langkah 5% */
            valueText.setText(formatSettingValue(def,
                    def.type == SettingsStore.Type.INT
                            ? Integer.toString((int) Math.round(v))
                            : SettingsStore.formatFloat(Math.round(v * 100.0) / 100.0)));
        };
        updateText.run();
        seek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean fromUser) { updateText.run(); }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        int pad = Math.round(20 * getResources().getDisplayMetrics().density);
        box.setPadding(pad, pad / 2, pad, pad / 2);
        String sliderHelp = settingHelp(def.key);
        if (!sliderHelp.isEmpty()) {
            TextView help = new TextView(this);
            help.setText(sliderHelp);
            help.setTextColor(INK_DIM);
            help.setTextSize(13);
            box.addView(help);
        }
        box.addView(valueText);
        box.addView(seek);
        showStyled(new AlertDialog.Builder(this).setTitle(settingLabel(def.key))
                .setView(box)
                .setPositiveButton(t("Simpan", "Save"), (d, w) -> {
                    double v = min + (max - min) * seek.getProgress() / steps;
                    String value;
                    if ("anisotropy".equals(def.key)) {
                        value = Integer.toString(snapAniso(v));
                    } else if ("frame_rate".equals(def.key)) {
                        value = v < 37.5 ? "30" : v < 52.5 ? "45" : v < 75 ? "60" : v < 105 ? "90" : "120";
                    } else if ("effect_scale".equals(def.key)) {
                        value = v < 0.625 ? "0.5" : v < 0.875 ? "0.75" : "1";
                    } else if ("texture_budget_mb".equals(def.key)) {
                        value = Integer.toString((int) (Math.round(v / 32.0) * 32));
                    } else if ("mob_res_pct".equals(def.key)) {
                        value = Integer.toString((int) Math.max(10, Math.min(100, Math.round(v / 5.0) * 5)));
                    } else if (def.type == SettingsStore.Type.INT) {
                        value = Integer.toString((int) Math.round(v));
                    } else {
                        value = SettingsStore.formatFloat(Math.round(v * 100.0) / 100.0);
                    }
                    applySettingValue(def, value, button);
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    /* v84: buka tautan kredit/referensi di browser; gagal = toast, bukan crash */
    private void openExternalUrl(String url) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (ActivityNotFoundException e) {
            toast(t("Tidak ada browser untuk membuka tautan.", "No browser available to open the link."));
        }
    }

    private void showSystemSettings() {
        if (busy) return;
        menu.openPanel(() -> {
            java.util.List<PanelRow> rows = new ArrayList<>();
            rows.add(new PanelRow(t("Kirim log", "Send log"),
                    LogUpload.endpointConfigured() ? "ZIP" : t("Perlu setup", "Setup needed"),
                    this::startLogUpload));
            rows.add(new PanelRow(t("Import update / DLC", "Import update / DLC"), "ZIP / PKG + work.bin",
                    this::showAddonImportChoice));
            rows.add(new PanelRow(t("Update / DLC terpasang", "Installed update / DLC"), t("Kelola", "Manage"),
                    this::showInstalledAddons));
            /* v194: toggle DLC kostum patch (dlc_patch_costume, default
             * mati) tepat di bawah Update/DLC; baris katalognya di tab
             * Game disembunyikan supaya tidak dobel. Key/nilai sama. */
            boolean dlcCostume = settingsStore != null
                    && settingsStore.getBool("dlc_patch_costume", false);
            rows.add(new PanelRow(t("Kostum DLC patch", "Patch DLC costumes"),
                    dlcCostume ? t("Nyala", "On") : t("Mati", "Off"),
                    () -> {
                        boolean now = settingsStore != null
                                && settingsStore.getBool("dlc_patch_costume", false);
                        writeSettingAsync(() -> settingsStore.setBool("dlc_patch_costume", !now));
                        toast(t("Kostum DLC patch ", "Patch DLC costumes ")
                                + (!now ? t("dinyalakan", "turned on") : t("dimatikan", "turned off"))
                                + t("; berlaku mulai Main berikutnya.", "; applies from the next Play."));
                    }));
            rows.add(new PanelRow(t("Semua setting game", "All game settings"), t("Sama seperti dalam game", "Same as in game"),
                    () -> showTabSettings("Game")));
            rows.add(new PanelRow(t("Simpan setting ke file", "Save settings to file"),
                    t("Tanpa mod", "No mods"), this::chooseSettingsBackupDestination));
            rows.add(new PanelRow(t("Pulihkan setting dari file", "Restore settings from file"),
                    t("Mod tidak diubah", "Mods unchanged"), this::chooseSettingsBackupSource));
            /* v197: DRIVER menu utama lagi, jadi baris SISTEM v194
             * dihapus (tidak dobel). Pintu Help tetap tidak ada
             * (menu_lang + reset di BAHASA). */
            rows.add(new PanelRow(t("Versi", "Version"), versionLabel(), null));
            /* v84: referensi build + kredit background, bisa diketuk (browser).
             * Kredit Naliylul tetap paling bawah (v80, diganti v132). */
            rows.add(new PanelRow(t("Referensi build: nativ-SP", "Build reference: nativ-SP"), "GitHub",
                    () -> openExternalUrl("https://github.com/Luufen/nativ-SP")));
            rows.add(new PanelRow("Background: Senran Kagura - Miyabi \u2014 Hyper///Soby", "Steam",
                    () -> openExternalUrl("https://steamcommunity.com/sharedfiles/filedetails/?id=1778727751")));
            rows.add(new PanelRow(t("Kredit", "Credit"), "Naliylul", null));   /* v80/v132: paling bawah SYSTEM */
            return new Panel(menuTitle(8),
                    t("Kirim log, update/DLC, dan versi.",
                      "Send log, update/DLC, and version."), 8, rows);
        });
    }

    /* Save/restore setting APK untuk A/B APK vs mod. File JSON hanya
     * berisi allowlist SettingsBackup: mod (file/nama/urutan/on-off dan
     * setting Miyabi), save game, DLC/update terpasang, patch bahasa,
     * driver kustom, dan identitas tidak ikut dan tidak diubah restore. */
    private java.util.Map<String, Object> launcherSettingsPrefs() {
        android.content.SharedPreferences p =
                getSharedPreferences("senran", MODE_PRIVATE);
        java.util.Map<String, Object> out = new java.util.LinkedHashMap<>();
        out.put("preset", p.getString("preset", "seimbang"));
        out.put("render", p.getString("render", "1x"));
        out.put("shadow", p.getString("shadow", "asli"));
        out.put("aspect", p.getString("aspect", "asli"));
        out.put("hud", p.getBoolean("hud", true));
        out.put("ui_lang", p.getString("ui_lang", "id"));
        out.put("freebattle_isolate", p.getBoolean("freebattle_isolate", true));
        return out;
    }

    private void chooseSettingsBackupDestination() {
        if (busy || settingsStore == null) return;
        Intent save = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        save.addCategory(Intent.CATEGORY_OPENABLE);
        save.setType("application/json");
        save.putExtra(Intent.EXTRA_TITLE, "senran-settings.json");
        try {
            startActivityForResult(save, SAVE_SETTINGS_BACKUP);
        } catch (ActivityNotFoundException e) {
            toast(t("Pemilih file Android tidak tersedia.",
                    "Android's file picker is unavailable."));
        }
    }

    private void chooseSettingsBackupSource() {
        if (busy || settingsStore == null) return;
        Intent open = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        open.addCategory(Intent.CATEGORY_OPENABLE);
        open.setType("*/*");
        open.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {
                "application/json", "text/plain", "application/octet-stream"});
        try {
            startActivityForResult(open, PICK_SETTINGS_BACKUP);
        } catch (ActivityNotFoundException e) {
            toast(t("Pemilih file Android tidak tersedia.",
                    "Android's file picker is unavailable."));
        }
    }

    private void exportSettingsBackup(Uri destination) {
        setSettingsBusy(t("Menyimpan setting...", "Saving settings..."));
        new Thread(() -> {
            String error = null;
            int count = 0;
            try {
                SettingsBackup.Backup backup = SettingsBackup.capture(
                        settingsStore, launcherSettingsPrefs());
                count = backup.settings.size() + backup.launcher.size();
                byte[] bytes = SettingsBackup.encode(
                        backup, System.currentTimeMillis())
                        .getBytes(StandardCharsets.UTF_8);
                try (OutputStream out = getContentResolver().openOutputStream(destination, "wt")) {
                    if (out == null) throw new java.io.IOException("file tujuan tidak bisa dibuka");
                    out.write(bytes);
                    out.flush();
                }
            } catch (Exception e) {
                Log.w(TAG, "save setting gagal", e);
                error = e.getMessage();
            }
            final String message = error;
            final int saved = count;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                setSettingsBusy(null);
                if (message == null) {
                    toast(t("Setting tersimpan (" + saved + " item). Mod tidak ikut.",
                            "Settings saved (" + saved + " items). Mods are not included."));
                    if (menu != null) menu.refresh();
                } else {
                    toast(t("Gagal menyimpan setting: ", "Could not save settings: ") + message);
                }
            });
        }, "settings-backup-save").start();
    }

    private void readSettingsBackup(Uri source) {
        setSettingsBusy(t("Membaca file setting...", "Reading settings file..."));
        new Thread(() -> {
            SettingsBackup.Backup backup = null;
            String error = null;
            try (InputStream in = getContentResolver().openInputStream(source)) {
                if (in == null) throw new java.io.IOException("file setting tidak bisa dibuka");
                java.io.ByteArrayOutputStream bytes = new java.io.ByteArrayOutputStream();
                byte[] chunk = new byte[8192];
                int n;
                while ((n = in.read(chunk)) >= 0) {
                    if (bytes.size() + n > SettingsBackup.MAX_BYTES)
                        throw new IllegalArgumentException("file setting terlalu besar");
                    bytes.write(chunk, 0, n);
                }
                backup = SettingsBackup.decode(
                        new String(bytes.toByteArray(), StandardCharsets.UTF_8));
            } catch (Exception e) {
                Log.w(TAG, "baca save setting gagal", e);
                error = e.getMessage();
            }
            final SettingsBackup.Backup parsed = backup;
            final String message = error;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                setSettingsBusy(null);
                if (parsed == null) {
                    toast(t("File setting tidak sah: ", "Invalid settings file: ") + message);
                    return;
                }
                confirmRestoreSettingsBackup(parsed);
            });
        }, "settings-backup-read").start();
    }

    private void confirmRestoreSettingsBackup(SettingsBackup.Backup backup) {
        int count = backup.settings.size() + backup.launcher.size();
        String ignored = backup.ignoredKeys > 0
                ? t("\n" + backup.ignoredKeys + " item tak dikenal/mod di file diabaikan.",
                    "\n" + backup.ignoredKeys + " unknown/mod items in the file will be ignored.")
                : "";
        showStyled(new AlertDialog.Builder(this)
                .setTitle(t("Pulihkan setting?", "Restore settings?"))
                .setMessage(t("Setting APK sekarang diganti persis isi file (" + count
                                + " item). Mod yang terpasang tidak diubah, save game tidak disentuh. "
                                + "Berlaku mulai Main berikutnya.",
                                "Current APK settings will be replaced exactly with the file (" + count
                                + " items). Installed mods are unchanged and game saves are untouched. "
                                + "Applies from the next Play.") + ignored)
                .setPositiveButton(t("Pulihkan", "Restore"),
                        (d, w) -> restoreSettingsBackup(backup))
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private void restoreSettingsBackup(SettingsBackup.Backup backup) {
        setSettingsBusy(t("Memulihkan setting...", "Restoring settings..."));
        new Thread(() -> {
            String error = null;
            SettingsBackup.Backup before = null;
            try {
                before = SettingsBackup.capture(settingsStore, launcherSettingsPrefs());
                applySettingsBackup(backup);
            } catch (Exception e) {
                Log.w(TAG, "restore setting gagal", e);
                error = e.getMessage();
                if (before != null) {
                    try { applySettingsBackup(before); }
                    catch (Exception rollback) {
                        Log.w(TAG, "rollback restore setting gagal", rollback);
                        error += "; rollback: " + rollback.getMessage();
                    }
                }
            }
            final String message = error;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                setSettingsBusy(null);
                uiEnglishCache = null;
                refreshLauncherLabels();
                refreshMacroSummaryCache();
                refreshFpsLabelCache();
                if (menu != null) menu.refresh();
                if (message == null) {
                    toast(t("Setting dipulihkan. Mod tidak diubah; berlaku Main berikutnya.",
                            "Settings restored. Mods unchanged; applies next Play."));
                } else {
                    toast(t("Gagal memulihkan setting: ",
                            "Could not restore settings: ") + message);
                }
            });
        }, "settings-backup-restore").start();
    }

    private void applySettingsBackup(SettingsBackup.Backup backup) throws Exception {
        SettingsBackup.RestorePlan plan =
                SettingsBackup.restorePlan(settingsStore, backup);
        settingsStore.apply(plan.settingChanges);

        android.content.SharedPreferences.Editor edit =
                getSharedPreferences("senran", MODE_PRIVATE).edit();
        for (String key : new String[] {"preset", "render", "shadow", "aspect",
                "hud", "ui_lang", "freebattle_isolate"}) edit.remove(key);
        for (java.util.Map.Entry<String, Object> e : plan.launcherValues.entrySet()) {
            if (e.getValue() instanceof Boolean)
                edit.putBoolean(e.getKey(), (Boolean) e.getValue());
            else
                edit.putString(e.getKey(), String.valueOf(e.getValue()));
        }
        if (!edit.commit()) throw new java.io.IOException("pref launcher tidak bisa disimpan");

        /* Cermin pref lama mengikuti settings.ini hasil restore. */
        settingsStore.importRenderChoice(this);
        settingsStore.importShadowChoice(this);
        settingsStore.importAspectChoice(this);
        settingsStore.importHudChoice(this);
    }

    /* v48 update/DLC. Batas penting: kode native APK ini hasil recompile
     * eboot base v1.00, jadi eboot/modul dari patch (mis. v1.21) TIDAK
     * bisa dijalankan dan tidak dipasang. Yang dipasang dari update hanya
     * file datanya, sebagai overlay di atas base yang bisa dimatikan /
     * dihapus kapan saja -- base tidak diubah. Data update mungkin
     * mengharapkan eboot baru, jadi sifatnya eksperimental. DLC dipasang
     * ke addcont0/<addon> dan dikenali game seperti di konsol. Keduanya
     * butuh work.bin pasangannya masing-masing. */
    private void showAddonImportChoice() {
        if (busy) return;
        if (!installed()) { toast(t("Import game dasar dulu, baru update/DLC.", "Import the base game first, then update/DLC.")); return; }
        showStyled(new AlertDialog.Builder(this).setTitle(t("Import update / DLC", "Import update / DLC"))
                .setMessage(t("Dari ZIP: file .zip berisi folder app/ dan/atau patch/ "
                        + "(app/PCSE00787/..., patch/PCSE00787/...) dan/atau addcont/PCSE00787/<id DLC>/.... "
                        + "Bila file yang sama ada di app dan patch, yang patch dipakai. "
                        + "Zip yang masih terenkripsi (ada sce_pfs/) akan diminta work.bin-nya "
                        + "lalu didekripsi di HP ini (patch: work.bin game dasar).\n\n"
                        + "Dari PKG: pilih PKG lalu work.bin pasangannya (DLC atau update).\n\n"
                        + "DLC dipasang utuh dan dikenali game. Update/patch: eboot barunya tidak bisa jalan "
                        + "di port ini (kode APK hasil recompile eboot v1.00), jadi hanya file datanya yang "
                        + "dipasang sebagai lapisan di atas game dasar — di bawah semua mod pengguna "
                        + "(mod > update/DLC > game dasar). Game dasar tidak diubah; lapisan update dan DLC "
                        + "bisa dimatikan/dihapus dari menu Update / DLC terpasang. Belum tentu cocok: "
                        + "data update bisa saja mengharapkan eboot baru. File update juga menimpa patch "
                        + "Bahasa Indonesia pada file yang sama. Berlaku mulai Main berikutnya.",
                      "From a ZIP: a .zip holding app/ and/or patch/ folders "
                        + "(app/PCSE00787/..., patch/PCSE00787/...) and/or addcont/PCSE00787/<DLC id>/.... "
                        + "When the same file is in app and patch, the patch one is used. "
                        + "A still-encrypted zip (holding sce_pfs/) asks for its work.bin and is "
                        + "decrypted on this phone (patch: the base game's work.bin).\n\n"
                        + "From a PKG: choose the PKG, then its matching work.bin (DLC or update).\n\n"
                        + "DLC is installed whole and recognised by the game. Update/patch: its new eboot "
                        + "cannot run in this port (the APK code is recompiled from the v1.00 eboot), so only "
                        + "its data files are installed as a layer over the base game — below every user mod "
                        + "(mods > update/DLC > base game). The base game is unchanged; the update layer and "
                        + "DLC can be turned off/removed from the Installed update / DLC menu. It may not "
                        + "match: update data may expect a new eboot. Update files also overwrite the "
                        + "Indonesian patch on the same files. Applies from the next Play."))
                .setPositiveButton(t("Import ZIP", "Import ZIP"),
                        (d, w) -> chooseImporterFile(PICK_ADDON_ZIP))
                .setNeutralButton(t("Import PKG", "Import PKG"), (d, w) -> showAddonPkgChoice())
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private void showAddonPkgChoice() {
        if (busy) return;
        showStyled(new AlertDialog.Builder(this).setTitle(t("Import update / DLC dari PKG", "Import update / DLC from PKG"))
                .setMessage(t("Pilih PKG lalu work.bin pasangannya. DLC dipasang utuh; "
                        + "update hanya file datanya sebagai lapisan di atas game dasar.",
                      "Choose the PKG, then its matching work.bin. DLC is installed whole; "
                        + "an update installs only its data files as a layer over the base game."))
                .setPositiveButton("Import DLC", (d, w) -> startAddonPick(PkgImporter.Kind.DLC))
                .setNeutralButton(t("Import update", "Import update"), (d, w) -> startAddonPick(PkgImporter.Kind.UPDATE))
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    /* v119: import update/DLC .zip (AddonZipStore): app/patch jadi lapisan
     * 00-update, addcont jadi DLC; atomik + rollback, keadaan nyala/mati
     * lama dipertahankan, berlaku mulai Main berikutnya.
     * v164: zip terenkripsi PFS (sce_pfs/) tidak lagi dipasang mentah —
     * AddonZipStore menolaknya, di sini diminta work.bin lalu impor yang
     * sama diulang untuk mendekripsinya di staging. */
    private void importAddonZipFile(Uri u) { importAddonZipFile(u, null); }

    private void importAddonZipFile(Uri u, Uri work) {
        if (busy) return;
        String name = displayName(u);
        showPatchProgress(t("Mengimpor update/DLC ZIP", "Importing update/DLC ZIP"));
        new Thread(() -> {
            try (InputStream in = getContentResolver().openInputStream(u)) {
                if (in == null) throw new java.io.IOException(t("file tidak bisa dibuka", "the file could not be opened"));
                byte[] workBin = work == null ? null : readWorkBin(work);
                AddonZipStore.Result r = new AddonZipStore(fs).importZip(in, workBin);
                Log.i(TAG, "addon zip: imported " + name + " layout=" + r.layout
                        + " updateFiles=" + r.updateFiles + " dlcCount=" + r.dlcIds.size()
                        + " dlcs=" + (r.dlcIds.size() <= 16 ? r.dlcIds
                                : r.dlcIds.subList(0, 16) + "…")
                        + " dlcFiles=" + r.dlcFiles + " skippedCode=" + r.skippedCode
                        + " decryptedPfsTrees=" + r.decryptedPfsTrees);
                StringBuilder msg = new StringBuilder();
                if (r.updateFiles > 0)
                    msg.append(t("Lapisan data update terpasang (", "Update data layer installed ("))
                       .append(r.updateFiles).append(t(" file, ", " files, "))
                       .append(modSizeLabel(r.updateBytes)).append(")")
                       .append(r.updateEnabled ? "" : t(" — masih MATI, nyalakan di SISTEM > Update / DLC terpasang",
                               " — still OFF, turn it on in SYSTEM > Installed update / DLC"))
                       .append(". ");
                if (!r.dlcIds.isEmpty()) {
                    /* v124: zip DLC lengkap bisa ratusan id; tampilkan jumlah
                     * + contoh awal saja, daftar penuh di SISTEM > terpasang. */
                    msg.append(r.dlcIds.size()).append(" DLC");
                    if (r.dlcIds.size() <= 8)
                        msg.append(" (").append(String.join(", ", r.dlcIds)).append(")");
                    else
                        msg.append(" (").append(String.join(", ", r.dlcIds.subList(0, 8)))
                           .append(", …)");
                    msg.append(t(" terpasang (", " installed (")).append(r.dlcFiles)
                       .append(t(" file). ", " files). "));
                }
                if (r.decryptedPfsTrees > 0)
                    msg.append(t("Zip terenkripsi PFS sudah didekripsi dengan work.bin. ",
                            "The encrypted PFS zip was decrypted with the work.bin. "));
                if (r.skippedCode > 0)
                    msg.append(r.skippedCode).append(t(" file kode dilewati. ", " code files skipped. "));
                msg.append(t("Mod pengguna tetap menang atas lapisan ini. Berlaku mulai Main berikutnya.",
                             "User mods still win over this layer. Applies from the next Play."));
                final String text = msg.toString();
                runOnUiThread(() -> { ready(); toast(text); });
            } catch (AddonZipStore.EncryptedPfsException e) {
                /* v164: belum ada yang dipasang; minta work.bin, ulangi. */
                Log.i(TAG, "addon zip: encrypted PFS, asking for work.bin: " + name);
                String message = e.getMessage();
                runOnUiThread(() -> {
                    ready();
                    showStyled(new AlertDialog.Builder(this)
                            .setTitle(t("Zip masih terenkripsi", "Zip is still encrypted"))
                            .setMessage(message + t("\n\nTidak ada yang dipasang; update/DLC lama dan game dasar tidak diubah.",
                                    "\n\nNothing was installed; the old update/DLC and base game are unchanged."))
                            .setPositiveButton(t("Pilih work.bin", "Choose work.bin"), (d, w) -> {
                                pendingAddonZip = u;
                                chooseImporterFile(PICK_ADDON_ZIP_WORK);
                            })
                            .setNegativeButton(t("Batal", "Cancel"), null));
                });
            } catch (Exception e) {
                Log.e(TAG, "importing addon zip", e);
                String message = e.getMessage() != null ? e.getMessage() : String.valueOf(e);
                runOnUiThread(() -> {
                    ready();
                    showStyled(new AlertDialog.Builder(this).setTitle(t("Import ZIP gagal", "ZIP import failed"))
                            .setMessage(message + t("\n\nTidak ada yang dipasang; update/DLC lama dan game dasar tidak diubah.",
                                    "\n\nNothing was installed; the old update/DLC and base game are unchanged."))
                            .setPositiveButton("OK", null));
                });
            }
        }, "addon-zip-import").start();
    }

    private void startAddonPick(PkgImporter.Kind kind) {
        pendingAddonKind = kind;
        pendingAddonPkg = null;
        toast(t("Pilih PKG ", "Choose the ") + (kind == PkgImporter.Kind.DLC ? "DLC" : "update") + t("-nya", " PKG"));
        chooseImporterFile(PICK_ADDON_PKG);
    }

    private void addonFileChosen(int request, Uri u) {
        try {
            getContentResolver().takePersistableUriPermission(u, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (Exception ignored) { }
        if (request == PICK_ADDON_PKG) {
            pendingAddonPkg = u;
            toast("PKG: " + displayName(u) + t("\nSekarang pilih work.bin pasangannya", "\nNow choose its matching work.bin"));
            chooseImporterFile(PICK_ADDON_WORK);
        } else if (pendingAddonKind != null && pendingAddonPkg != null) {
            runAddonImport(pendingAddonKind, pendingAddonPkg, u);
            pendingAddonKind = null;
            pendingAddonPkg = null;
        }
    }

    private File updateDir() { return new File(new File(fs, "repatch"), "00-update"); }
    private File updateOffMarker() { return new File(new File(fs, "repatch"), "00-update.off"); }

    private void runAddonImport(PkgImporter.Kind kind, Uri pkg, Uri work) {
        if (busy) return;
        showPatchProgress(kind == PkgImporter.Kind.DLC
                ? t("Mengimpor DLC", "Importing DLC") : t("Mengimpor data update", "Importing update data"));
        new Thread(() -> {
            File importing = new File(fs, ".addon.importing");
            try {
                byte[] workBin = readWorkBin(work);
                fs.mkdirs();
                delete(importing);
                PkgImporter.Result[] holder = new PkgImporter.Result[1];
                try (ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(pkg, "r")) {
                    if (pfd == null) throw new Exception(t("PKG tidak bisa dibuka.", "The PKG could not be opened."));
                    holder[0] = PkgImporter.importPkg(pkgSource(pfd), workBin, importing,
                            importProgress(), kind);
                }
                PkgImporter.Result result = holder[0];
                File dest = kind == PkgImporter.Kind.DLC
                        ? new File(new File(fs, "addcont0"), result.addon)
                        : updateDir();
                dest.getParentFile().mkdirs();
                File backup = new File(dest.getParentFile(), dest.getName() + ".old");
                delete(backup);
                boolean hadOld = dest.isDirectory() && dest.renameTo(backup);
                if (!importing.renameTo(dest)) {
                    if (hadOld) backup.renameTo(dest);
                    throw new Exception(t("Hasil import tidak bisa dipasang.", "The import result could not be installed."));
                }
                delete(backup);
                if (kind == PkgImporter.Kind.UPDATE) updateOffMarker().delete();
                final String msg = kind == PkgImporter.Kind.DLC
                        ? "DLC " + result.addon + t(" terpasang (", " installed (") + result.filesWritten + t(" file).", " files).")
                        : t("Data update v", "Update data v") + result.version + t(" terpasang (", " installed (") + result.filesWritten
                                + t(" file data, ", " data files, ") + result.filesSkipped
                                + t(" file kode dilewati). Bisa dimatikan di SISTEM.",
                                    " code files skipped). It can be turned off in SYSTEM.");
                runOnUiThread(() -> { ready(); toast(msg); });
            } catch (Exception e) {
                Log.e(TAG, "importing addon", e);
                delete(importing);
                String message = e.getMessage() != null ? e.getMessage() : String.valueOf(e);
                runOnUiThread(() -> {
                    ready();
                    showStyled(new AlertDialog.Builder(this).setTitle(t("Import gagal", "Import failed"))
                            .setMessage(message + t("\n\nGame dasar tidak diubah.", "\n\nThe base game was not changed."))
                            .setPositiveButton("OK", null));
                });
            }
        }, "addon-import").start();
    }

    private void showInstalledAddons() {
        if (busy) return;
        java.util.List<String> labels = new java.util.ArrayList<>();
        java.util.List<Runnable> actions = new java.util.ArrayList<>();
        File update = updateDir();
        if (update.isDirectory()) {
            boolean off = updateOffMarker().isFile();
            labels.add(t("Update (data): ", "Update (data): ") + (off ? t("MATI", "OFF") : t("NYALA", "ON"))
                    + t(" — ketuk untuk ", " — tap to ")
                    + (off ? t("menyalakan", "turn on") : t("mematikan", "turn off")));
            actions.add(() -> {
                if (off) updateOffMarker().delete();
                else try { updateOffMarker().createNewFile(); } catch (Exception ignored) { }
                toast(t("Lapisan data update ", "Update data layer ") + (off ? t("dinyalakan.", "turned on.") : t("dimatikan.", "turned off.")));
            });
            labels.add(t("Hapus data update", "Delete update data"));
            actions.add(() -> { delete(update); updateOffMarker().delete(); toast(t("Data update dihapus.", "Update data deleted.")); });
        }
        AddonZipStore addonStore = new AddonZipStore(fs);
        for (AddonZipStore.Dlc dlc : addonStore.listDlcs()) {
            labels.add("DLC " + dlc.id + ": " + (dlc.enabled ? t("NYALA", "ON") : t("MATI", "OFF"))
                    + t(" — ketuk untuk ", " — tap to ")
                    + (dlc.enabled ? t("mematikan", "turn off") : t("menyalakan", "turn on")));
            actions.add(() -> {
                try {
                    addonStore.setDlcEnabled(dlc.id, !dlc.enabled);
                    toast("DLC " + dlc.id + (dlc.enabled
                            ? t(" dimatikan; berlaku mulai Main berikutnya.", " turned off; applies from the next Play.")
                            : t(" dinyalakan; berlaku mulai Main berikutnya.", " turned on; applies from the next Play.")));
                } catch (Exception e) {
                    toast(t("Gagal mengubah DLC: ", "Could not change the DLC: ") + e.getMessage());
                }
            });
            labels.add(t("Hapus DLC ", "Delete DLC ") + dlc.id);
            actions.add(() -> {
                try {
                    addonStore.deleteDlc(dlc.id);
                    toast("DLC " + dlc.id + t(" dihapus.", " deleted."));
                } catch (Exception e) {
                    toast(t("Gagal menghapus DLC: ", "Could not delete the DLC: ") + e.getMessage());
                }
            });
        }
        if (labels.isEmpty()) {
            toast(t("Belum ada update/DLC terpasang.", "No update/DLC installed yet."));
            return;
        }
        showStyled(new AlertDialog.Builder(this).setTitle(t("Update / DLC terpasang", "Installed update / DLC"))
                .setItems(labels.toArray(new String[0]), (d, which) -> actions.get(which).run())
                .setNegativeButton(t("Tutup", "Close"), null));
    }

    private String versionLabel() {
        try { return getPackageManager().getPackageInfo(getPackageName(), 0).versionName; }
        catch (Exception e) { return ""; }
    }

    private String driverLabel() {
        DriverStore.Driver d = drivers.selected();
        return d != null ? d.label : t("Driver sistem", "System driver");
    }

    /* v88 label FPS ringkasan (kanan atas + subjudul MAIN): dinamis dari
     * setting tersimpan yang sama dengan dalam game (frame_rate +
     * framegen di settings.ini bersama; SettingsStore tidak meng-cache,
     * tiap get membaca ulang disk). Dulu hardcoded "30 FPS" walau Native
     * 60/framegen dipilih. Dibaca onDraw, jadi di-cache seperti
     * macroSummaryCache dan diperbarui di onResume (perubahan dalam
     * game), sesudah tiap tulisan setting launcher selesai, dan saat
     * bahasa UI diganti. Framegen sah: 30->45/60, 45->90, 60->120;
     * kombinasi tidak valid dilabeli apa adanya. */
    private volatile String fpsLabelCache = "30 FPS";
    private void refreshFpsLabelCache() {
        if (settingsStore == null) return;
        int frameRate = settingsStore.getInt("frame_rate", 30);
        int fg = settingsStore.getInt("framegen", 0);
        int snapped = frameRate >= 120 ? 120 : frameRate >= 90 ? 90
                : frameRate >= 60 ? 60 : frameRate >= 45 ? 45 : 30;
        int mult = fg == 150 ? 150 : fg == 200 ? 200 : fg == 1 && snapped == 30 ? 200 : 0;
        boolean valid = (snapped == 30 && (mult == 150 || mult == 200))
                || ((snapped == 45 || snapped == 60) && mult == 200);
        String baseLabel = Integer.toString(snapped);
        fpsLabelCache = valid ? baseLabel + "\u2192" + (snapped * mult / 100) + " FPS"
                : mult != 0 || fg != 0 ? baseLabel + " FPS (" + t("frame tambahan tidak dipakai", "extra frames not used") + ")"
                : baseLabel + " FPS";
    }
    private String fpsLabel() { return fpsLabelCache; }

    private String renderLabel() {
        double scale = settingsStore == null ? 1 : settingsStore.getFloat("render_scale", 1);
        int mode = settingsStore == null ? 0 : settingsStore.getInt("render_scale_mode", 0);
        if (scale < 1) scale = 1;   /* nilai lama 0,5x/0,75x dimigrasi ke 1x */
        String n = SettingsStore.formatFloat(scale);
        if (t("id", "en").equals("id")) n = n.replace('.', ',');
        if (scale == 2 && mode == 1) return t("2x Smart", "2x Smart");
        if (scale == 1) return "1x (default)";
        return n + "x";
    }

    private void showRenderSettings() {
        String[] labels = {
            t("1x (default) — 960x544, paling ringan", "1x (default) — 960x544, lightest"),
            t("1,5x — 1440x816, lebih tajam", "1.5x — 1440x816, sharper"),
            t("2x Full — 1920x1080, semua gambar 2x", "2x Full — 1920x1080, everything at 2x"),
            t("2x Smart — gambar utama 2x, efek dan 2D lebih ringan",
              "2x Smart — main picture 2x, effects and 2D lighter"),
            t("2,5x — 2400x1360, sangat berat", "2.5x — 2400x1360, very heavy"),
            t("3x — 2880x1632, sangat berat", "3x — 2880x1632, very heavy"),
            t("4x — 3840x2176, sangat berat", "4x — 3840x2176, very heavy"),
            t("5x — 4800x2720, sangat berat", "5x — 4800x2720, very heavy"),
            t("6x — 5760x3264, sangat berat", "6x — 5760x3264, very heavy")
        };
        String[] values = {"1x", "1_5x", "2x_penuh", "2x_pintar", "2_5x", "3x", "4x", "5x", "6x"};
        double[] scales = {1, 1.5, 2, 2, 2.5, 3, 4, 5, 6};
        double scale = settingsStore == null ? 1 : settingsStore.getFloat("render_scale", 1);
        int mode = settingsStore == null ? 0 : settingsStore.getInt("render_scale_mode", 0);
        int current = -1;
        for (int i = 0; i < values.length; i++)
            if (scales[i] == scale && (scale != 2 || (i == 3) == (mode == 1))) current = i;
        showStyled(new AlertDialog.Builder(this)
                .setTitle(t("Resolusi", "Resolution"))
                .setSingleChoiceItems(labels, current, (d, which) -> {
                    d.dismiss();
                    Runnable apply = () -> {
                        writeSettingAsync(() -> settingsStore.exportRenderChoice(this, values[which]));
                        Toast.makeText(this, t("Resolusi utama ", "Main resolution ")
                                + labels[which].split(" —")[0]
                                + t(" dipakai mulai Main berikutnya.",
                                    " applies from the next Play."),
                                Toast.LENGTH_LONG).show();
                    };
                    if (scales[which] > 2)
                        confirmHighResolution(labels[which].split(" —")[0], apply);
                    else
                        apply.run();
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private String effectsLabel() {
        int v = settingsStore == null ? 0 : settingsStore.getInt("effects_mode", 0);
        return v == 1 ? t("Dikurangi", "Reduced") : v == 2 ? t("Mati", "Off") : t("Penuh", "Full");
    }

    private void showEffectsSettings() {
        String[] labels = {
            t("Penuh — semua efek seperti aslinya (default; Maksimal memakai ini)",
              "Full — all effects as original (default; Maximum uses this)"),
            t("Dikurangi — partikel/efek transparan 0,5x, semua dipertahankan bila bisa (fallback separuh)",
              "Reduced — transparent particles/effects at 0.5x, all kept when possible (half fallback)"),
            t("Mati — tanpa efek transparan; karakter dan menu tetap tampil",
              "Off — no transparent effects; characters and menus still show")
        };
        int current = Math.max(0, Math.min(2, settingsStore.getInt("effects_mode", 0)));
        showStyled(new AlertDialog.Builder(this).setTitle(t("Efek", "Effects"))
                .setSingleChoiceItems(labels, current, (d, which) -> {
                    writeSettingAsync(() -> settingsStore.setInt("effects_mode", which));
                    Toast.makeText(this, t("Efek ", "Effects ") + labels[which].split(" —")[0]
                            + t(" dipakai mulai Main berikutnya (di dalam game berlaku langsung)",
                                " applies from the next Play (at once in game)"),
                            Toast.LENGTH_LONG).show();
                    d.dismiss();
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private String shadowLabel() {
        int v = settingsStore == null ? 0 : settingsStore.getInt("shadow_mode", 0);
        return v == 1 ? t("Setengah", "Half") : v == 2 ? t("Mati", "Off") : t("Asli", "Original");
    }

    private void showShadowSettings() {
        String[] labels = {
            t("Asli — bayangan seperti game (default; Maksimal memakai ini)",
              "Original — shadow as in the game (default; Maximum uses this)"),
            t("Setengah — bayangan diperbarui lebih jarang, lebih ringan",
              "Half — shadows update less often, lighter"),
            t("Mati — tanpa bayangan, paling ringan",
              "Off — no shadow, lightest")
        };
        int current = Math.max(0, Math.min(2, settingsStore.getInt("shadow_mode", 0)));
        showStyled(new AlertDialog.Builder(this).setTitle(t("Bayangan", "Shadow"))
                .setSingleChoiceItems(labels, current, (d, which) -> {
                    writeSettingAsync(() -> settingsStore.setInt("shadow_mode", which));
                    Toast.makeText(this, t("Bayangan ", "Shadow ") + labels[which].split(" —")[0]
                            + t(" dipakai mulai Main berikutnya (di dalam game berlaku langsung)",
                                " applies from the next Play (at once in game)"),
                            Toast.LENGTH_LONG).show();
                    d.dismiss();
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private String sub3dLabel() {
        int v = settingsStore == null ? 0 : settingsStore.getInt("sub3d_scale", 0);
        return v == 1 ? t("3D 0,75x, menu 1x", "3D 0.75x, menus 1x")
                : v == 2 ? t("3D 0,5x, menu 1x", "3D 0.5x, menus 1x")
                : t("Mati (3D penuh)", "Off (full 3D)");
    }

    private void showSub3dSettings() {
        String[] labels = {
            t("Mati — dunia 3D penuh (default; Maksimal memakai ini)",
              "Off — full 3D world (default; Maximum uses this)"),
            t("3D 0,75x — dunia 3D lebih ringan, menu dan tulisan tetap jelas",
              "3D 0.75x — lighter 3D world, menus and text stay clear"),
            t("3D 0,5x — dunia 3D paling ringan, gambar 3D lebih lembut; menu dan tulisan tetap jelas",
              "3D 0.5x — lightest 3D world, softer 3D picture; menus and text stay clear")
        };
        int current = Math.max(0, Math.min(2, settingsStore.getInt("sub3d_scale", 0)));
        showStyled(new AlertDialog.Builder(this).setTitle(t("Render 3D (menu tetap)", "Render 3D (menus unchanged)"))
                .setSingleChoiceItems(labels, current, (d, which) -> {
                    writeSettingAsync(() -> settingsStore.setInt("sub3d_scale", which));
                    Toast.makeText(this, t("Resolusi 3D saja ", "3D-only resolution ") + labels[which].split(" —")[0]
                            + t(" dipakai mulai Main berikutnya (di dalam game berlaku langsung)",
                                " applies from the next Play (at once in game)"),
                            Toast.LENGTH_LONG).show();
                    d.dismiss();
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    /* v113 Cheat bawaan PCSE00787 base 1.00 (offset terbukti dari eboot
     * itu sendiri, lihat senran_cheats.h): HP tak terbatas, SP tak
     * terbatas, zeni maksimum; semua mati secara default, sakelar sama
     * di launcher + dalam game (Game > Cheat), yang dinyalakan dicatat
     * di log. Unlock-all sengaja tidak ada (bitfield progress bersama,
     * tidak aman). Impor file VitaCheat .psv milik pemain tetap ada;
     * sakelarnya tampil di dalam game, semua mati sesudah impor. */
    private File cheatsFile() {
        File ext = getExternalFilesDir(null);
        return new File(ext != null ? ext : getFilesDir(), "cheats.psv");
    }

    private int cheatsCount() {
        File f = cheatsFile();
        if (!f.isFile()) return 0;
        int n = 0;
        try (BufferedReader r = new BufferedReader(new InputStreamReader(
                new FileInputStream(f), StandardCharsets.UTF_8))) {
            String line;
            while ((line = r.readLine()) != null) {
                String t = line.trim();
                if (t.startsWith("_V0") || t.startsWith("_V1")) n++;
            }
        } catch (Exception ignored) { }
        return n;
    }

    private String cheatsLabel() {
        int n = cheatsCount();
        int on = 0;
        if (settingsStore != null) {
            if (settingsStore.getBool("cheat_hp", false)) on++;
            if (settingsStore.getBool("cheat_sp", false)) on++;
            if (settingsStore.getBool("cheat_zeni", false)) on++;
        }
        String base = on > 0 ? on + t(" cheat bawaan nyala", " built-in cheats on")
                : t("Cheat bawaan mati", "Built-in cheats off");
        return n > 0 ? base + " + " + n + t(" cheat .psv", " .psv cheats") : base;
    }

    private void showCheatsSettings() {
        int n = cheatsCount();
        float density = getResources().getDisplayMetrics().density;
        int pad = Math.round(20 * density);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(pad, pad / 2, pad, pad / 2);
        TextView msg = new TextView(this);
        msg.setText(t(
            "Cheat bawaan untuk game ini, semua mati secara default. "
            + "Sakelar yang sama juga ada di dalam game (Game > Cheat). "
            + "Cheat bisa merusak game/save — simpan salinan save dulu.\n\n"
            + "File cheat (.psv) milikmu juga bisa diimpor; sakelarnya tampil di dalam game, semua mati secara default."
            + (n > 0 ? "\n\nFile sekarang berisi " + n + " cheat." : "\n\nBelum ada file cheat."),
            "Built-in cheats for this game, all off by default. "
            + "The same switches are in game (Game > Cheats). "
            + "Cheats can break the game/saves — keep a copy of your saves first.\n\n"
            + "You can also import your own cheat (.psv) file; its switches appear in game, all off by default."
            + (n > 0 ? "\n\nThe current file holds " + n + " cheats." : "\n\nNo cheat file yet.")));
        msg.setTextColor(INK);
        msg.setTextSize(14);
        box.addView(msg);
        String[][] builtin = {
            {"cheat_hp", t("HP tak terbatas", "Infinite HP")},
            {"cheat_sp", t("SP tak terbatas (ninja gauge)", "Infinite SP (ninja gauge)")},
            {"cheat_zeni", t("Zeni maksimum (9.999.999)", "Max zeni (9,999,999)")},
        };
        for (String[] c : builtin) {
            CheckBox cb = new CheckBox(this);
            cb.setText(c[1]);
            cb.setTextColor(INK);
            cb.setTextSize(15);
            cb.setChecked(settingsStore != null && settingsStore.getBool(c[0], false));
            cb.setOnCheckedChangeListener((v, checked) ->
                    writeSettingAsync(() -> settingsStore.setBool(c[0], checked)));
            box.addView(cb);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.addView(box);
        AlertDialog.Builder b = new AlertDialog.Builder(this).setTitle("Cheat")
                .setView(scroll)
                .setPositiveButton(t("Impor file .psv", "Import .psv file"),
                        (d, w) -> chooseImporterFile(PICK_CHEATS))
                .setNegativeButton(t("Tutup", "Close"), null);
        if (n > 0) b.setNeutralButton(t("Hapus file cheat", "Remove cheat file"), (d, w) -> {
            writeSettingAsync(() -> {
                cheatsFile().delete();
                settingsStore.set("cheats_on", "");
            });
            toast(t("File cheat dihapus; berlaku mulai Main berikutnya.",
                    "Cheat file removed; applies from the next Play."));
        });
        showStyled(b);
    }

    private void importCheatsFile(Uri u) {
        new Thread(() -> {
            try {
                File dst = cheatsFile();
                File tmp = new File(dst.getPath() + ".tmp");
                long total = 0;
                try (InputStream in = getContentResolver().openInputStream(u);
                     OutputStream out = new FileOutputStream(tmp)) {
                    if (in == null) throw new java.io.IOException("tidak bisa dibuka");
                    byte[] buf = new byte[65536]; int k;
                    while ((k = in.read(buf)) > 0) {
                        total += k;
                        if (total > (4L << 20)) throw new java.io.IOException("file cheat terlalu besar (>4 MB)");
                        out.write(buf, 0, k);
                    }
                }
                if (!tmp.renameTo(dst)) {
                    try (InputStream in = new FileInputStream(tmp);
                         OutputStream out = new FileOutputStream(dst)) {
                        byte[] buf = new byte[65536]; int k;
                        while ((k = in.read(buf)) > 0) out.write(buf, 0, k);
                    }
                    tmp.delete();
                }
                settingsStore.set("cheats_on", "");   // semua mati secara default
                int n = cheatsCount();
                Log.i(TAG, "cheats: imported " + displayName(u) + " (" + total + " bytes, " + n + " cheats), all off by default");
                runOnUiThread(() -> toast(n > 0
                        ? t("File cheat terimpor: " + n + " cheat, semua mati. Nyalakan di dalam game: Game > Cheat.",
                            "Cheat file imported: " + n + " cheats, all off. Enable them in game: Game > Cheats.")
                        : t("File terimpor tapi tidak ada cheat _V0/_V1 yang terbaca.",
                            "File imported but no _V0/_V1 cheats were readable.")));
            } catch (Exception e) {
                Log.e(TAG, "importing cheats file", e);
                runOnUiThread(() -> toast(t("File cheat tidak bisa diimpor: ", "Cheat file could not be imported: ") + e.getMessage()));
            }
        }, "cheats-import").start();
    }

    /* v117 MODS: loader mod .zip di atas overlay repatch (ModStore).
     * Baris MODS di panel TAMPILAN tepat sesudah Cheat. Mod impor baru
     * default MATI; nyala/mati, prioritas naik/turun, dan hapus di sini;
     * semua berlaku mulai Main berikutnya. Mod pengguna menang atas
     * lapisan data update (00-update), file game asli tidak pernah
     * ditimpa, dan daftar yang sama tampil read-only di dalam game
     * (Game > MODS). */
    private ModStore modStore() { return new ModStore(fs); }

    private String modsLabel() {
        try {
            java.util.List<ModStore.Mod> mods = modStore().list();
            if (mods.isEmpty()) return t("Belum ada mod", "No mods yet");
            int on = 0;
            for (ModStore.Mod m : mods) if (m.enabled) on++;
            return on + "/" + mods.size() + t(" mod nyala", " mods on");
        } catch (Exception e) {
            return t("Belum ada mod", "No mods yet");
        }
    }

    private String modSizeLabel(long bytes) {
        if (bytes >= (1L << 30)) return String.format(java.util.Locale.ROOT, "%.1f GB", bytes / (double) (1L << 30));
        if (bytes >= (1L << 20)) return String.format(java.util.Locale.ROOT, "%.1f MB", bytes / (double) (1L << 20));
        if (bytes >= (1L << 10)) return (bytes >> 10) + " KB";
        return bytes + " B";
    }

    /* v185 hierarki MODS Nelliel: MODS -> Umum/Karakter/
     * Kostum/Lainnya -> Karakter per karakter -> daftar mod.
     * Klasifikasi ModStore.classify, satu mod satu grup,
     * Ikaruga selalu ada untuk badan Miyabi. Di dalam game
     * hierarki sama dengan tombol Buka/Tutup.
     * v139: prioritas sebenarnya global (ModStore.move menukar tetangga
     * di daftar global), tapi di daftar per karakter tetangga itu bisa
     * mod grup lain yang tidak terlihat dan nomor barisnya nomor grup,
     * jadi geser terasa tidak bisa melewati grup lain (mis. sweater vs
     * mod transform beda grup). Sekarang ada tombol "Prioritas global"
     * (semua mod satu daftar, #1 menang) dan baris di daftar grup
     * menampilkan peringkat global #N yang sama. */
    private void showModsSettings() {
        if (busy) return;
        ModStore store = modStore();
        java.util.List<ModStore.Mod> mods = store.list();
        float density = getResources().getDisplayMetrics().density;
        int pad = Math.round(20 * density);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(pad, pad / 2, pad, pad / 2);
        TextView msg = new TextView(this);
        msg.setText(t(
            "Pencet kelompok untuk nyala/mati, prioritas, hapus. "
            + "Urutan global diatur di Prioritas global (seret ≡).\n\n"
            + "Mod baru default MATI, berlaku Main berikutnya. "
            + "Mod bisa merusak game/save — simpan salinan save dulu."
            + (store.updatePresent()
                ? "\n\nLapisan data update: " + (store.updateEnabled() ? "NYALA" : "MATI")
                  + " (di bawah semua mod; atur di SISTEM > Update / DLC terpasang)."
                : "")
            + (mods.isEmpty() ? "\n\nBelum ada mod terpasang." : ""),
            "Tap a group for on/off, priority, delete. "
            + "Global order is set in Global priority (drag ≡).\n\n"
            + "New mods are OFF by default, apply next Play. "
            + "Mods can break the game/saves — keep a copy of your saves first."
            + (store.updatePresent()
                ? "\n\nUpdate data layer: " + (store.updateEnabled() ? "ON" : "OFF")
                  + " (below every mod; manage it in SYSTEM > Installed update / DLC)."
                : "")
            + (mods.isEmpty() ? "\n\nNo mods installed yet." : "")));
        msg.setTextColor(INK);
        msg.setTextSize(14);
        box.addView(msg);
        AlertDialog[] holder = new AlertDialog[1];
        if (!mods.isEmpty()) {
            Button global = new Button(this);
            global.setText(t("Prioritas global — ", "Global priority — ")
                    + mods.size() + t(" mod, #1 menang  ›", " mods, #1 wins  ›"));
            global.setAllCaps(false);
            styleValuePill(global, true, density);
            global.setOnClickListener(v -> {
                if (holder[0] != null) holder[0].dismiss();
                showModsGlobal();
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.topMargin = Math.round(6 * density);
            box.addView(global, lp);
        }
        String[] groupNames = {
            t("Umum", "General"), t("Karakter", "Character"),
            t("Kostum", "Costume"), t("Lainnya", "Other")};
        for (int gid = 0; gid < 4; gid++) {
            int total = 0, on = 0;
            for (ModStore.Mod m : mods) if (m.forGroup(gid)) { total++; if (m.enabled) on++; }
            Button b = new Button(this);
            b.setText(groupNames[gid] + (total == 0
                    ? t(" — belum ada mod  ›", " — no mods yet  ›")
                    : " — " + on + "/" + total + t(" mod nyala  ›", " mods on  ›")));
            b.setAllCaps(false);
            styleValuePill(b, on > 0, density);
            final int group = gid;
            b.setOnClickListener(v -> {
                if (holder[0] != null) holder[0].dismiss();
                if (group == ModStore.GROUP_KARAKTER) showModsCharacters();
                else showModsGroup(group, ModStore.CHAR_GENERAL);
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.topMargin = Math.round(6 * density);
            box.addView(b, lp);
        }
        Button ryofu = new Button(this);
        ryofu.setText(t("Ryofu — badan Yoruichi/Ryofu  ›", "Ryofu — Yoruichi/Ryofu body  ›"));
        ryofu.setAllCaps(false);
        styleValuePill(ryofu, settingsStore.getBool("yoruichi_body", true), density);
        ryofu.setOnClickListener(v -> {
            if (holder[0] != null) holder[0].dismiss();
            showModsGroup(ModStore.GROUP_KARAKTER, 31);
        });
        LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        rlp.topMargin = Math.round(6 * density);
        box.addView(ryofu, rlp);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(box);
        holder[0] = showStyled(new AlertDialog.Builder(this).setTitle("MODS")
                .setView(scroll)
                .setPositiveButton(t("Impor mod .zip", "Import mod .zip"),
                        (d, w) -> chooseImporterFile(PICK_MOD))
                .setNegativeButton(t("Tutup", "Close"), null), 0.92f);
    }

    private void showModsCharacters() {
        if (busy) return;
        java.util.List<ModStore.Mod> mods = modStore().list();
        float density = getResources().getDisplayMetrics().density;
        int pad = Math.round(20 * density);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(pad, pad / 2, pad, pad / 2);
        TextView msg = new TextView(this);
        msg.setText(t("Pencet nama karakter untuk daftar modnya. Ikaruga selalu ada untuk pilihan badan Miyabi, Ryofu untuk badan Yoruichi.",
                      "Tap a character for its mod list. Ikaruga is always present for Miyabi body options, Ryofu for the Yoruichi body."));
        msg.setTextColor(INK);
        msg.setTextSize(14);
        box.addView(msg);
        AlertDialog[] holder = new AlertDialog[1];
        for (int cid = 0; cid < ModStore.CHAR_NAMES.length; cid++) {
            int total = 0, on = 0;
            for (ModStore.Mod m : mods)
                if (m.forPrimaryCharacter(cid)) { total++; if (m.enabled) on++; }
            if (total == 0 && cid != 1) continue;
            Button b = new Button(this);
            b.setText(ModStore.CHAR_NAMES[cid] + (total == 0
                    ? t(" — belum ada mod  ›", " — no mods yet  ›")
                    : " — " + on + "/" + total + t(" mod nyala  ›", " mods on  ›")));
            b.setAllCaps(false);
            styleValuePill(b, on > 0, density);
            final int character = cid;
            b.setOnClickListener(v -> {
                if (holder[0] != null) holder[0].dismiss();
                showModsGroup(ModStore.GROUP_KARAKTER, character);
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.topMargin = Math.round(6 * density);
            box.addView(b, lp);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.addView(box);
        holder[0] = showStyled(new AlertDialog.Builder(this)
                .setTitle("MODS — " + t("Karakter", "Character"))
                .setView(scroll)
                .setPositiveButton(t("Impor mod .zip", "Import mod .zip"),
                        (d, w) -> chooseImporterFile(PICK_MOD))
                .setNegativeButton(t("Kembali", "Back"),
                        (d, w) -> showModsSettings()), 0.92f);
    }

    private void showModsGroup(int group, int character) {
        if (busy) return;
        ModStore store = modStore();
        java.util.List<ModStore.Mod> all = store.list();
        java.util.List<ModStore.Mod> mods = new java.util.ArrayList<>();
        for (ModStore.Mod m : all)
            if (m.forGroup(group)
                    && (group != ModStore.GROUP_KARAKTER
                        || m.primaryCharacter == character)) mods.add(m);
        String groupName = group == ModStore.GROUP_UMUM ? t("Umum", "General")
                : group == ModStore.GROUP_KARAKTER ? (character == 31 ? "Ryofu" : ModStore.CHAR_NAMES[character])
                : group == ModStore.GROUP_KOSTUM ? t("Kostum", "Costume")
                : t("Lainnya", "Other");
        float density = getResources().getDisplayMetrics().density;
        int pad = Math.round(20 * density);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(pad, pad / 2, pad, pad / 2);
        TextView msg = new TextView(this);
        msg.setText(t(
            "Mod kelompok " + groupName
            + ". # = peringkat global (#1 menang). Naik/turun menukar "
            + "dengan mod di atas/bawahnya dalam urutan global; untuk "
            + "semua mod satu daftar pakai Prioritas global (seret ≡). "
            + "Berlaku Main berikutnya."
            + (mods.isEmpty() ? "\n\nBelum ada mod di kelompok ini." : ""),
            "Mods in group " + groupName
            + ". # = global rank (#1 wins). Up/down swaps with the mod "
            + "above/below in the global order; for every mod in one list "
            + "use Global priority (drag ≡). Applies next Play."
            + (mods.isEmpty() ? "\n\nNo mods in this group yet." : "")));
        msg.setTextColor(INK);
        msg.setTextSize(14);
        box.addView(msg);
        AlertDialog[] holder = new AlertDialog[1];
        /* v122: pilihan badan mod Miyabi, sama dengan Game > MODS in-game
         * (settings.ini file game miyabi_body_normal/transform). */
        String[][] bodyRows = !(group == ModStore.GROUP_KARAKTER && (character == 1 || character == 31))
                ? new String[0][0] : character == 31 ? new String[][] {
            {"yoruichi_body", t("Mod Yoruichi: badan dress Ryofu (Ninja30)",
                                "Yoruichi mod: Ryofu dress body (Ninja30)"), "1", "Yoruichi", "Ryofu"}}
                : new String[][] {
            {"miyabi_body_normal", t("Mod Miyabi: badan Normal (Uniform/FreeCos)",
                                     "Miyabi mod: Normal body (Uniform/FreeCos)"), "0", "Miyabi", "Ikaruga"},
            {"miyabi_body_transform", t("Mod Miyabi: badan Transform (Ninja)",
                                        "Miyabi mod: Transform body (Ninja)"), "1", "Miyabi", "Ikaruga"}};
        for (String[] br : bodyRows) {
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(0, Math.round(6 * density), 0, Math.round(6 * density));
            TextView label = new TextView(this);
            label.setText(br[1]);
            label.setTextColor(INK);
            label.setTextSize(14);
            row.addView(label, new LinearLayout.LayoutParams(0,
                    LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
            boolean modBody = settingsStore.getBool(br[0], "1".equals(br[2]));
            Button pick = new Button(this);
            pick.setText(modBody ? br[3] : br[4]);
            styleValuePill(pick, modBody, density);
            pick.setOnClickListener(v -> {
                try {
                    settingsStore.setBool(br[0], !modBody);
                    toast(br[1] + ": " + (!modBody ? br[3] : br[4])
                            + t("; berlaku pada load misi berikutnya.",
                                "; applies at the next mission load."));
                } catch (Exception e) {
                    toast(t("Gagal menyimpan: ", "Could not save: ") + e.getMessage());
                }
                if (holder[0] != null) holder[0].dismiss();
                showModsGroup(group, character);
            });
            row.addView(pick);
            box.addView(row);
        }
        for (int i = 0; i < mods.size(); i++) {
            ModStore.Mod m = mods.get(i);
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(0, Math.round(6 * density), 0, Math.round(6 * density));
            TextView label = new TextView(this);
            StringBuilder sb = new StringBuilder();
            /* v139: peringkat global, bukan nomor dalam grup ini */
            sb.append('#').append(all.indexOf(m) + 1).append("  ").append(m.displayName());
            if (m.version != null && !m.version.trim().isEmpty()) sb.append(" v").append(m.version.trim());
            if (m.author != null && !m.author.trim().isEmpty())
                sb.append(t(" oleh ", " by ")).append(m.author.trim());
            sb.append("\n").append(m.files).append(t(" file, ", " files, ")).append(modSizeLabel(m.bytes));
            if (m.description != null && !m.description.trim().isEmpty())
                sb.append("\n").append(m.description.trim());
            label.setText(sb.toString());
            label.setTextColor(INK);
            label.setTextSize(14);
            row.addView(label, new LinearLayout.LayoutParams(0,
                    LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
            Button toggle = new Button(this);
            toggle.setText(m.enabled ? t("NYALA", "ON") : t("MATI", "OFF"));
            styleValuePill(toggle, m.enabled, density);
            toggle.setOnClickListener(v -> {
                try {
                    store.setEnabled(m, !m.enabled);
                    toast(t("Mod ", "Mod ") + m.displayName() + (m.enabled
                            ? t(" dinyalakan; berlaku mulai Main berikutnya.", " turned on; applies from the next Play.")
                            : t(" dimatikan; berlaku mulai Main berikutnya.", " turned off; applies from the next Play.")));
                } catch (Exception e) {
                    toast(t("Gagal mengubah mod: ", "Could not change the mod: ") + e.getMessage());
                }
                if (holder[0] != null) holder[0].dismiss();
                showModsGroup(group, character);
            });
            row.addView(toggle);
            Button up = new Button(this);
            up.setText("↑");
            styleValuePill(up, false, density);
            up.setEnabled(all.indexOf(m) > 0);
            up.setOnClickListener(v -> moveMod(holder, m, -1, () -> showModsGroup(group, character)));
            row.addView(up);
            Button down = new Button(this);
            down.setText("↓");
            styleValuePill(down, false, density);
            down.setEnabled(all.indexOf(m) < all.size() - 1);
            down.setOnClickListener(v -> moveMod(holder, m, 1, () -> showModsGroup(group, character)));
            row.addView(down);
            Button del = new Button(this);
            del.setText(t("Hapus", "Delete"));
            styleValuePill(del, false, density);
            del.setOnClickListener(v -> showStyled(new AlertDialog.Builder(this)
                    .setTitle(t("Hapus mod?", "Delete mod?"))
                    .setMessage(m.displayName() + t(
                            "\n\nFolder mod dihapus. File game asli dan save tidak disentuh.",
                            "\n\nThe mod folder is deleted. Original game files and saves are untouched."))
                    .setPositiveButton(t("Hapus", "Delete"), (d, w) -> {
                        try {
                            store.delete(m.folder);
                            toast(t("Mod dihapus; berlaku mulai Main berikutnya.",
                                    "Mod deleted; applies from the next Play."));
                        } catch (Exception e) {
                            toast(t("Gagal menghapus mod: ", "Could not delete the mod: ") + e.getMessage());
                        }
                        if (holder[0] != null) holder[0].dismiss();
                        showModsGroup(group, character);
                    })
                    .setNegativeButton(t("Batal", "Cancel"), null)));
            row.addView(del);
            box.addView(row);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.addView(box);
        holder[0] = showStyled(new AlertDialog.Builder(this).setTitle("MODS — " + groupName)
                .setView(scroll)
                .setPositiveButton(t("Impor mod .zip", "Import mod .zip"),
                        (d, w) -> chooseImporterFile(PICK_MOD))
                .setNegativeButton(t("Kembali", "Back"), (d, w) -> {
                    if (group == ModStore.GROUP_KARAKTER) showModsCharacters();
                    else showModsSettings();
                }), 0.92f);
    }

    /* v139: label grup/karakter pemilik mod untuk daftar global;
     * tanpa karakter = Umum, multi-karakter digabung koma. */
    private String modGroupLabel(ModStore.Mod m) {
        String base = m.group == ModStore.GROUP_UMUM ? t("Umum", "General")
                : m.group == ModStore.GROUP_KARAKTER ? t("Karakter", "Character")
                : m.group == ModStore.GROUP_KOSTUM ? t("Kostum", "Costume")
                : t("Lainnya", "Other");
        if (m.primaryCharacter >= 0
                && m.primaryCharacter < ModStore.CHAR_NAMES.length)
            base += " • " + ModStore.CHAR_NAMES[m.primaryCharacter];
        if (m.characters != null && m.characters.length > 1)
            base += " (" + m.characters.length + " "
                    + t("karakter", "characters") + ")";
        return base;
    }

    /* v139: semua mod pengguna dalam satu daftar urutan prioritas
     * global (#1 paling atas = menang), supaya mod bisa digeser
     * melewati mod grup/karakter lain dengan tetangganya terlihat.
     * Overlay 005-freebattle dan lapisan 00-update bukan mod pengguna
     * (ModStore.list menyaringnya) jadi tidak tampil dan tidak ikut
     * bergeser di sini. Hapus tetap di daftar grup karakter. */
    private void showModsGlobal() { showModsGlobal(0); }

    /* v194 Prioritas global drag & drop: pegangan ≡ di kiri tiap baris.
     * Drag manual di LinearLayout dalam ScrollView (tanpa RecyclerView):
     * sentuh ≡ = ScrollView dilarang intercept (anti-konflik scroll),
     * baris mengikuti jari (translationY), tetangga bergeser live saat
     * tengah baris melewati tengah tetangga, tepi atas/bawah dialog
     * auto-scroll. Lepas = commit SEKALI ModStore.reorder(permute folders)
     * (renumber lama, .off ikut); urutan tidak berubah = tanpa commit.
     * ACTION_CANCEL = batal total: urutan + scroll dipulihkan, disk tidak
     * disentuh. Urutan anak TIDAK diubah selama drag (tetangga hanya
     * translationY) dan commit/toggle diterapkan in-place tanpa dismiss
     * + buka ulang dialog (force close saat mod digeser, video Nelliel
     * 2026-12-22: baris terangkat, dialog menutup, aplikasi keluar).
     * Daftar grup tetap tombol naik/turun. */
    private void showModsGlobal(int restoreScrollY) {
        if (busy) return;
        ModStore store = modStore();
        java.util.List<ModStore.Mod> order = new ArrayList<>(store.list());
        float density = getResources().getDisplayMetrics().density;
        int pad = Math.round(20 * density);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(pad, pad / 2, pad, pad / 2);
        TextView msg = new TextView(this);
        msg.setText(t(
            "#1 paling atas menang. Seret ≡ untuk mengubah urutan; "
            + "berlaku mulai Main berikutnya."
            + (order.isEmpty() ? "\n\nBelum ada mod terpasang." : ""),
            "#1 at the top wins. Drag ≡ to reorder; "
            + "applies from the next Play."
            + (order.isEmpty() ? "\n\nNo mods installed yet." : "")));
        msg.setTextColor(INK);
        msg.setTextSize(14);
        box.addView(msg);
        LinearLayout listBox = new LinearLayout(this);
        listBox.setOrientation(LinearLayout.VERTICAL);
        box.addView(listBox);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(box);
        AlertDialog[] holder = new AlertDialog[1];

        /* State drag bersama semua pegangan; baris aktif dari tag pegangan. */
        final class Drag implements View.OnTouchListener {
            View row;
            ModStore.Mod mod;
            float grabOffset;      /* jari ke tepi atas baris, koordinat listBox */
            float lastRawY;
            int startScrollY;
            int startIndex;        /* indeks baris saat drag mulai */
            int targetIndex;       /* indeks tujuan live (belum commit) */
            java.util.List<String> origFolders;
            boolean active;
            final Runnable autoScroll = new Runnable() {
                @Override public void run() {
                    if (!active) return;
                    int[] loc = new int[2];
                    scroll.getLocationOnScreen(loc);
                    int edge = Math.round(64 * density);
                    int step = Math.round(14 * density);
                    if (lastRawY < loc[1] + edge) scroll.scrollBy(0, -step);
                    else if (lastRawY > loc[1] + scroll.getHeight() - edge)
                        scroll.scrollBy(0, step);
                    moveTo(lastRawY);
                    scroll.postDelayed(this, 16);
                }
            };

            private float fingerY(float rawY) {
                int[] loc = new int[2];
                listBox.getLocationOnScreen(loc);
                return rawY - loc[1];
            }

            /* Label #N mengikuti urutan hipotetis (mod di targetIndex);
             * urutan anak listBox sendiri TIDAK diubah selama drag. */
            private void renumberLabels() {
                java.util.List<ModStore.Mod> hypo = new ArrayList<>(order);
                if (active && mod != null && hypo.remove(mod))
                    hypo.add(Math.max(0, Math.min(targetIndex, hypo.size())), mod);
                for (int i = 0; i < listBox.getChildCount(); i++) {
                    View r = listBox.getChildAt(i);
                    Object[] holderTag = (Object[]) r.getTag();
                    TextView label = (TextView) holderTag[0];
                    int rank = hypo.indexOf(holderTag[1]);
                    label.setText("#" + (rank + 1) + "  " + label.getTag());
                }
            }

            private void moveTo(float rawY) {
                if (!active || row == null) return;
                float desiredTop = fingerY(rawY) - grabOffset;
                float center = desiredTop + row.getHeight() / 2f;
                int target = 0;
                for (int i = 0; i < listBox.getChildCount(); i++) {
                    View other = listBox.getChildAt(i);
                    if (other == row) continue;
                    if (other.getTop() + other.getHeight() / 2f < center) target++;
                }
                /* JANGAN removeView/addView baris yang sedang disentuh
                 * di tengah gesture: pegangan ≡ adalah anak baris itu,
                 * melepas ancestor target sentuh membuat Android
                 * membatalkan/mengacaukan dispatch sentuh (force close
                 * saat mod digeser, video Nelliel 2026-12-22). Urutan
                 * anak tetap; tetangga di antara start..target digeser
                 * visual sebesar tinggi baris aktif, commit sekali
                 * sesudah jari lepas di finish(). */
                if (target != targetIndex) {
                    targetIndex = target;
                    for (int i = 0; i < listBox.getChildCount(); i++) {
                        View other = listBox.getChildAt(i);
                        if (other == row) continue;
                        float shift = 0;
                        if (startIndex < targetIndex && i > startIndex && i <= targetIndex)
                            shift = -row.getHeight();
                        else if (targetIndex < startIndex && i >= targetIndex && i < startIndex)
                            shift = row.getHeight();
                        other.setTranslationY(shift);
                    }
                    renumberLabels();
                }
                row.setTranslationY(desiredTop - row.getTop());
            }

            private void finish(boolean commit) {
                if (!active) return;
                active = false;
                scroll.removeCallbacks(autoScroll);
                scroll.requestDisallowInterceptTouchEvent(false);
                View doneRow = row;
                ModStore.Mod doneMod = mod;
                int from = startIndex, to = targetIndex;
                row = null;
                mod = null;
                for (int i = 0; i < listBox.getChildCount(); i++)
                    listBox.getChildAt(i).setTranslationY(0);
                if (doneRow != null) {
                    doneRow.setElevation(0);
                    doneRow.setBackground(null);
                }
                if (!commit || doneMod == null || to == from) {
                    /* Batal/tidak berubah: urutan anak tidak pernah
                     * diubah selama drag, cukup label + scroll pulih,
                     * disk utuh. */
                    targetIndex = from;
                    renumberLabels();
                    if (!commit) scroll.scrollTo(0, startScrollY);
                    return;
                }
                java.util.List<ModStore.Mod> newOrder = new ArrayList<>(order);
                newOrder.remove(doneMod);
                newOrder.add(Math.max(0, Math.min(to, newOrder.size())), doneMod);
                java.util.List<String> folders = new ArrayList<>();
                for (ModStore.Mod m : newOrder) folders.add(m.folder);
                if (folders.equals(origFolders)) { renumberLabels(); return; }
                try {
                    store.reorder(folders);
                } catch (Exception e) {
                    toast(t("Gagal mengubah prioritas: ", "Could not change priority: ")
                            + e.getMessage());
                    targetIndex = from;
                    renumberLabels();
                    return;
                }
                /* Commit sukses: terapkan urutan baru di dialog yang
                 * sama (gesture sudah selesai, aman menyusun ulang
                 * anak). JANGAN dismiss + buka ulang dialog di sini:
                 * jalur itu yang terlihat di video sebelum aplikasi
                 * keluar (dialog menutup, launcher sesaat, home). */
                order.clear();
                order.addAll(newOrder);
                java.util.Map<String, View> byFolder = new HashMap<>();
                for (int i = 0; i < listBox.getChildCount(); i++) {
                    View r = listBox.getChildAt(i);
                    byFolder.put(((ModStore.Mod) ((Object[]) r.getTag())[1]).folder, r);
                }
                java.util.List<View> rows = new ArrayList<>();
                for (ModStore.Mod m : order) rows.add(byFolder.get(m.folder));
                /* reorder() menomori ulang folder di disk (010,020,...)
                 * pada objek daftar internalnya; objek di sini harus
                 * ikut nama baru supaya drag berikutnya tetap permutasi
                 * sah (dulu ditangani dismiss + buka ulang/list()). */
                for (int i = 0; i < order.size(); i++) {
                    order.get(i).priority = (i + 1) * 10;
                    order.get(i).folder = String.format(java.util.Locale.ROOT,
                            "%03d-%s", order.get(i).priority, order.get(i).slug);
                }
                listBox.removeAllViews();
                for (View r : rows) if (r != null) listBox.addView(r);
                targetIndex = to;
                renumberLabels();
                toast(t("Prioritas mod diubah; berlaku mulai Main berikutnya.",
                        "Mod priority changed; applies from the next Play."));
            }

            @Override public boolean onTouch(View handle, MotionEvent e) {
                switch (e.getActionMasked()) {
                    case MotionEvent.ACTION_DOWN: {
                        if (active) return true;
                        row = (View) handle.getTag();
                        mod = (ModStore.Mod) ((Object[]) row.getTag())[1];
                        lastRawY = e.getRawY();
                        grabOffset = fingerY(lastRawY) - row.getTop();
                        startScrollY = scroll.getScrollY();
                        origFolders = new ArrayList<>();
                        for (ModStore.Mod m : order) origFolders.add(m.folder);
                        startIndex = listBox.indexOfChild(row);
                        targetIndex = startIndex;
                        active = true;
                        /* Anti-konflik: selama drag dari ≡, ScrollView
                         * (dan induknya) tidak boleh mengambil alih sentuh. */
                        scroll.requestDisallowInterceptTouchEvent(true);
                        if (handle.getParent() != null)
                            handle.getParent().requestDisallowInterceptTouchEvent(true);
                        row.setBackground(glassCard(density, true));
                        row.setElevation(8 * density);
                        /* tanpa bringToFront: urutan anak listBox = urutan prioritas */
                        scroll.removeCallbacks(autoScroll);
                        scroll.postDelayed(autoScroll, 16);
                        return true;
                    }
                    case MotionEvent.ACTION_MOVE:
                        if (!active) return false;
                        lastRawY = e.getRawY();
                        moveTo(lastRawY);
                        return true;
                    case MotionEvent.ACTION_UP:
                        if (!active) return false;
                        lastRawY = e.getRawY();
                        moveTo(lastRawY);
                        finish(true);
                        return true;
                    case MotionEvent.ACTION_CANCEL:
                    case MotionEvent.ACTION_POINTER_UP:
                        if (!active) return false;
                        finish(false);
                        return true;
                    default:
                        return active;
                }
            }
        }
        Drag drag = new Drag();

        for (int i = 0; i < order.size(); i++) {
            ModStore.Mod m = order.get(i);
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(0, Math.round(6 * density), 0, Math.round(6 * density));
            TextView handle = new TextView(this);
            handle.setText("≡");
            handle.setTextColor(GOLD);
            handle.setTextSize(26);
            handle.setGravity(Gravity.CENTER);
            handle.setContentDescription(t("Seret untuk mengubah prioritas ",
                    "Drag to change priority ") + m.displayName());
            int hp = Math.round(14 * density);
            handle.setPadding(hp, Math.round(10 * density), hp, Math.round(10 * density));
            handle.setTag(row);
            handle.setOnTouchListener(drag);
            row.addView(handle);
            TextView label = new TextView(this);
            StringBuilder sb = new StringBuilder();
            sb.append(m.displayName());
            if (m.version != null && !m.version.trim().isEmpty()) sb.append(" v").append(m.version.trim());
            if (m.author != null && !m.author.trim().isEmpty())
                sb.append(t(" oleh ", " by ")).append(m.author.trim());
            sb.append("\n").append(modGroupLabel(m))
              .append(" • ").append(m.files).append(t(" file, ", " files, "))
              .append(modSizeLabel(m.bytes));
            label.setTag(sb.toString());   /* teks dasar tanpa #N, untuk renumber live */
            label.setText("#" + (i + 1) + "  " + sb);
            label.setTextColor(INK);
            label.setTextSize(14);
            row.addView(label, new LinearLayout.LayoutParams(0,
                    LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
            /* v195: JANGAN setTag(android.R.id.text1,...) -- key wajib
             * resource-id aplikasi, android.R.id melempar
             * IllegalArgumentException (force close buka Prioritas
             * global v194). Satu holder Object[]{label, mod}. */
            row.setTag(new Object[] {label, m});
            Button toggle = new Button(this);
            toggle.setText(m.enabled ? t("NYALA", "ON") : t("MATI", "OFF"));
            styleValuePill(toggle, m.enabled, density);
            toggle.setOnClickListener(v -> {
                /* In-place seperti commit drag: tanpa dismiss + buka
                 * ulang dialog. */
                try {
                    store.setEnabled(m, !m.enabled);
                    toggle.setText(m.enabled ? t("NYALA", "ON") : t("MATI", "OFF"));
                    styleValuePill(toggle, m.enabled, density);
                    toast(t("Mod ", "Mod ") + m.displayName() + (m.enabled
                            ? t(" dinyalakan; berlaku mulai Main berikutnya.", " turned on; applies from the next Play.")
                            : t(" dimatikan; berlaku mulai Main berikutnya.", " turned off; applies from the next Play.")));
                } catch (Exception e) {
                    toast(t("Gagal mengubah mod: ", "Could not change the mod: ") + e.getMessage());
                }
            });
            row.addView(toggle);
            listBox.addView(row);
        }
        holder[0] = showStyled(new AlertDialog.Builder(this)
                .setTitle("MODS — " + t("Prioritas global", "Global priority"))
                .setView(scroll)
                .setPositiveButton(t("Impor mod .zip", "Import mod .zip"),
                        (d, w) -> chooseImporterFile(PICK_MOD))
                .setNegativeButton(t("Kembali", "Back"), (d, w) -> showModsSettings()), 0.92f);
        if (restoreScrollY > 0)
            scroll.post(() -> scroll.scrollTo(0, restoreScrollY));
    }

    /* Geser satu langkah dalam urutan global lalu buka lagi daftar
     * asal (grup karakter atau Prioritas global) supaya peringkat
     * # baru langsung terlihat. */
    private void moveMod(AlertDialog[] holder, ModStore.Mod m, int dir, Runnable reopen) {
        try {
            modStore().move(m.folder, dir);
            toast(t("Prioritas mod diubah; berlaku mulai Main berikutnya.",
                    "Mod priority changed; applies from the next Play."));
        } catch (Exception e) {
            toast(t("Gagal mengubah prioritas: ", "Could not change priority: ") + e.getMessage());
        }
        if (holder[0] != null) holder[0].dismiss();
        reopen.run();
    }

    private void importModFile(Uri u) {
        String name = displayName(u);
        toast(t("Mengimpor mod ", "Importing mod ") + name + "…");
        new Thread(() -> {
            try (InputStream in = getContentResolver().openInputStream(u)) {
                if (in == null) throw new java.io.IOException(t("file tidak bisa dibuka", "the file could not be opened"));
                ModStore.ImportResult r = modStore().importZip(in, name);
                Log.i(TAG, "mods: imported " + name + " as " + r.mod.folder
                        + " (" + r.mod.files + " files, " + r.mod.bytes + " bytes, replaced=" + r.replaced
                        + ", enabled=" + r.mod.enabled + ")");
                runOnUiThread(() -> {
                    toast(r.replaced
                            ? t("Mod diperbarui: " + r.mod.displayName()
                                    + (r.mod.enabled ? " (tetap NYALA)" : " (tetap MATI)")
                                    + "; berlaku mulai Main berikutnya.",
                                "Mod updated: " + r.mod.displayName()
                                    + (r.mod.enabled ? " (still ON)" : " (still OFF)")
                                    + "; applies from the next Play.")
                            : t("Mod terimpor: " + r.mod.displayName()
                                    + " (MATI). Nyalakan di menu MODS; berlaku mulai Main berikutnya.",
                                "Mod imported: " + r.mod.displayName()
                                    + " (OFF). Turn it on in the MODS menu; applies from the next Play."));
                    if (menu != null) menu.refresh();
                    showModsSettings();
                });
            } catch (Exception e) {
                Log.e(TAG, "importing mod", e);
                runOnUiThread(() -> showStyled(new AlertDialog.Builder(this)
                        .setTitle(t("Impor mod gagal", "Mod import failed"))
                        .setMessage(String.valueOf(e.getMessage()) + t(
                                "\n\nTidak ada yang dipasang; mod lama dan file game asli tidak diubah.",
                                "\n\nNothing was installed; existing mods and original game files are unchanged."))
                        .setPositiveButton("OK", null)));
            }
        }, "mod-import").start();
    }

    /* v120 FREE BATTLE (FreeBattleStore): arena Shinobi Girl's Heart misi 1
     * karakter pilihan, musuh boss + stage diganti lewat overlay mod
     * 005-freebattle (menang atas mod pengguna, default MATI, berlaku mulai
     * Main berikutnya). Pilihan terakhir di pref senran/freebattle_*;
     * sumber kebenaran aktif = store.current() (overlay 005- bukan mod
     * pengguna, sejak v139 tidak tampil/tidak ikut geser di MODS).
     * Save terbaru selalu dipakai (2026-12-20): tidak ada restore/
     * rollback/prompt backup lama; isolasi hanya salinan pengaman. */
    private int freeBattlePref(String key, int def) {
        return getSharedPreferences("senran", MODE_PRIVATE).getInt(key, def);
    }
    private void freeBattleSavePrefs(int player, int enemy, int stage) {
        getSharedPreferences("senran", MODE_PRIVATE).edit()
                .putInt("freebattle_player", player)
                .putInt("freebattle_enemy", enemy)
                .putInt("freebattle_stage", stage).commit();
    }
    private String freeBattleLabel() {
        try {
            FreeBattleStore.Config c = new FreeBattleStore(fs).current();
            if (c.enabled && c.player >= 0 && c.enemy >= 0)
                return t("NYALA ", "ON ") + FreeBattleStore.charName(c.player)
                        + " vs " + FreeBattleStore.charName(c.enemy) + ", " + FreeBattleStore.stageName(c.stage);
            return t("Mati", "Off");
        } catch (Exception e) {
            return t("Mati", "Off");
        }
    }
    /* Terapkan pilihan; gagal = toast + pilihan lama tetap berlaku. */
    private boolean freeBattleApply(int player, int enemy, int stage) {
        try {
            FreeBattleStore.Result r = new FreeBattleStore(fs).apply(player, enemy, stage);
            Log.i(TAG, r.logLine());
            freeBattleSavePrefs(player, enemy, stage);
            toast(t("Free Battle nyala: ", "Free Battle on: ")
                    + FreeBattleStore.charName(player) + " vs " + FreeBattleStore.charName(enemy)
                    + ", " + FreeBattleStore.stageName(stage) + t("; berlaku mulai Main berikutnya.", "; applies from the next Play."));
            return true;
        } catch (Exception e) {
            Log.e(TAG, "freebattle apply", e);
            toast(t("Free Battle gagal: ", "Free Battle failed: ") + e.getMessage());
            return false;
        }
    }
    private void showFreeBattleSettings() {
        if (busy) return;
        if (!installed()) {
            toast(t("Import game dasar dulu, baru Free Battle.", "Import the base game first, then Free Battle."));
            return;
        }
        FreeBattleStore store = new FreeBattleStore(fs);
        FreeBattleStore.Config cur = store.current();
        int playerRaw = cur.present && cur.player >= 0 ? cur.player : freeBattlePref("freebattle_player", 1);
        int enemyRaw = cur.present && cur.enemy >= 0 ? cur.enemy : freeBattlePref("freebattle_enemy", 15);
        final int player = FreeBattleStore.charOk(playerRaw) ? playerRaw : 1;  /* v172 bounds */
        final int enemy = FreeBattleStore.charOk(enemyRaw) ? enemyRaw : 15;
        int stage = cur.present && cur.stage >= 0 ? cur.stage : freeBattlePref("freebattle_stage", 12);
        boolean isolate = getSharedPreferences("senran", MODE_PRIVATE)
                .getBoolean("freebattle_isolate", true);
        float density = getResources().getDisplayMetrics().density;
        int pad = Math.round(20 * density);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(pad, pad / 2, pad, pad / 2);
        TextView msg = new TextView(this);
        msg.setText(t(
            "Nyalakan, lalu Main > Shinobi Girl's Heart > Homura > misi 1 (stage Homura). "
            + "Musuh & stage diganti, zako/mob wave dihilangkan (true 1vs1); cerita misi tetap bawaan misi itu.\n\n"
            + "Save TERBARU selalu dipakai, termasuk kostum/aksesori/rambut dressing room. "
            + "Backup lama tidak pernah dipulihkan dan tidak ada prompt restore yang membuang "
            + "progres; Isolasi save hanya membuat salinan pengaman sekali.\n\n"
            + "Default MATI, berlaku mulai Main berikutnya. Di dalam game juga bisa diganti "
            + "tanpa restart: menu Game > FREE BATTLE (terbuka sendiri saat masuk Nirkabel "
            + "Lokal di Dojo), berlaku pada load misi berikutnya. Overlay-nya tampil di MODS sebagai "
            + "\"Free Battle (otomatis)\" dan menang atas mod lain untuk file yang sama.",
            "Turn it on, then Play > Shinobi Girl's Heart > Homura > mission 1 (Homura's stage). "
            + "Enemy & stage are replaced, zako/mob waves removed (true 1vs1); the mission story stays that mission's own.\n\n"
            + "The LATEST save is always used, including dressing-room outfits/accessories/hair. "
            + "An old backup is never restored and there is no restore prompt discarding "
            + "progress; Save isolation only makes a one-time safety copy.\n\n"
            + "Off by default, applies from the next Play. It can also be changed in game "
            + "without a restart: menu Game > FREE BATTLE (opens by itself when you enter "
            + "Wireless Local in the Dojo), applying at the next mission load. Its overlay shows in MODS as "
            + "\"Free Battle (otomatis)\" and wins over other mods for the same files."));
        msg.setTextColor(INK);
        msg.setTextSize(14);
        box.addView(msg);
        AlertDialog[] holder = new AlertDialog[1];
        Runnable reopen = () -> {
            if (holder[0] != null) holder[0].dismiss();
            if (menu != null) menu.refresh();
            showFreeBattleSettings();
        };
        /* baris label + tombol nilai, pola MODS */
        java.util.function.BiConsumer<String, Button> addRow = (label, button) -> {
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(0, Math.round(6 * density), 0, Math.round(6 * density));
            TextView tv = new TextView(this);
            tv.setText(label);
            tv.setTextColor(INK);
            tv.setTextSize(15);
            row.addView(tv, new LinearLayout.LayoutParams(0,
                    LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
            row.addView(button);
            box.addView(row);
        };
        Button toggle = new Button(this);
        toggle.setText(cur.enabled ? t("NYALA", "ON") : t("MATI", "OFF"));
        styleValuePill(toggle, cur.enabled, density);
        toggle.setOnClickListener(v -> {
            if (cur.enabled) {
                try {
                    store.disable();
                    Log.i(TAG, "freebattle: disabled");
                    toast(t("Free Battle mati; berlaku mulai Main berikutnya.",
                            "Free Battle off; applies from the next Play."));
                } catch (Exception e) {
                    toast(t("Gagal mematikan Free Battle: ", "Could not turn Free Battle off: ") + e.getMessage());
                }
            } else {
                freeBattleApply(player, enemy, stage);
            }
            reopen.run();
        });
        addRow.accept("Free Battle", toggle);
        Button playerBtn = new Button(this);
        playerBtn.setText(FreeBattleStore.charName(player));
        styleValuePill(playerBtn, false, density);
        playerBtn.setOnClickListener(v -> showStyled(new AlertDialog.Builder(this)
                .setTitle(t("Karakter (masuk lewat Girl's Heart Homura misi 1)",
                            "Character (enter via Homura Girl's Heart mission 1)"))
                .setSingleChoiceItems(FreeBattleStore.CHAR_PICKER_NAMES,
                        FreeBattleStore.pickerIndexForChar(player), (d, which) -> {
                    d.dismiss();
                    int chosen = FreeBattleStore.charForPickerIndex(which);
                    if (chosen < 0) return;
                    if (!cur.enabled || freeBattleApply(chosen, enemy, stage)) {
                        if (!cur.enabled) freeBattleSavePrefs(chosen, enemy, stage);
                        reopen.run();
                    }
                })
                .setNegativeButton(t("Batal", "Cancel"), null)));
        addRow.accept(t("Karakter (masuk lewat Girl's Heart Homura misi 1)",
                        "Character (enter via Homura Girl's Heart mission 1)"), playerBtn);
        Button enemyBtn = new Button(this);
        enemyBtn.setText(FreeBattleStore.charName(enemy));
        styleValuePill(enemyBtn, false, density);
        enemyBtn.setOnClickListener(v -> showStyled(new AlertDialog.Builder(this)
                .setTitle(t("Musuh", "Enemy"))
                .setSingleChoiceItems(FreeBattleStore.CHAR_PICKER_NAMES,
                        FreeBattleStore.pickerIndexForChar(enemy), (d, which) -> {
                    d.dismiss();
                    int chosen = FreeBattleStore.charForPickerIndex(which);
                    if (chosen < 0) return;
                    if (!cur.enabled || freeBattleApply(player, chosen, stage)) {
                        if (!cur.enabled) freeBattleSavePrefs(player, chosen, stage);
                        reopen.run();
                    }
                })
                .setNegativeButton(t("Batal", "Cancel"), null)));
        addRow.accept(t("Musuh", "Enemy"), enemyBtn);
        String[] stageLabels = new String[FreeBattleStore.STAGES.length];
        int stageIdx = 0;
        for (int i = 0; i < stageLabels.length; i++) {
            stageLabels[i] = FreeBattleStore.stageName(FreeBattleStore.STAGES[i]);
            if (FreeBattleStore.STAGES[i] == stage) stageIdx = i;
        }
        final int stageIdxF = stageIdx;
        Button stageBtn = new Button(this);
        stageBtn.setText(FreeBattleStore.stageName(stage));
        styleValuePill(stageBtn, false, density);
        stageBtn.setOnClickListener(v -> showStyled(new AlertDialog.Builder(this)
                .setTitle("Stage")
                .setSingleChoiceItems(stageLabels, stageIdxF, (d, which) -> {
                    d.dismiss();
                    int chosen = FreeBattleStore.STAGES[which];
                    if (!cur.enabled || freeBattleApply(player, enemy, chosen)) {
                        if (!cur.enabled) freeBattleSavePrefs(player, enemy, chosen);
                        reopen.run();
                    }
                })
                .setNegativeButton(t("Batal", "Cancel"), null)));
        addRow.accept("Stage", stageBtn);
        Button isolateBtn = new Button(this);
        isolateBtn.setText(isolate ? t("NYALA", "ON") : t("MATI", "OFF"));
        styleValuePill(isolateBtn, isolate, density);
        isolateBtn.setOnClickListener(v -> {
            getSharedPreferences("senran", MODE_PRIVATE).edit()
                    .putBoolean("freebattle_isolate", !isolate).commit();
            toast(!isolate
                    ? t("Isolasi save nyala: salinan pengaman saja, save terbaru tetap dipakai dan tidak dipulihkan.",
                        "Save isolation on: safety copy only, the latest save stays in use and is never restored over.")
                    : t("Isolasi save mati: hasil Free Battle tercatat di save.",
                        "Save isolation off: Free Battle results are recorded in the save."));
            reopen.run();
        });
        addRow.accept(t("Isolasi save", "Save isolation"), isolateBtn);
        if (store.hasSaveBackup()) {
            /* Backup lama hanya boleh dibuang, tidak dipulihkan:
             * memulihkannya akan menimpa progres + kostum dressing
             * room terbaru (Nelliel 2026-12-20). */
            Button discardBtn = new Button(this);
            discardBtn.setText(t("Buang backup", "Discard backup"));
            styleValuePill(discardBtn, false, density);
            discardBtn.setOnClickListener(v -> {
                try {
                    store.discardSaveBackup();
                    Log.i(TAG, "freebattle: save backup discarded from FREE BATTLE page (latest save kept)");
                    toast(t("Backup dibuang, save terbaru tetap dipakai.", "Backup discarded, latest save kept."));
                } catch (Exception e) {
                    toast(t("Gagal membuang backup: ", "Could not discard backup: ") + e.getMessage());
                }
                reopen.run();
            });
            addRow.accept(t("Backup lama ada (tidak dipakai)", "Old backup exists (unused)"), discardBtn);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.addView(box);
        holder[0] = showStyled(new AlertDialog.Builder(this).setTitle("FREE BATTLE")
                .setView(scroll)
                .setNegativeButton(t("Tutup", "Close"), null), 0.92f);
    }

    /* Preload Free Battle: ketuk FREE BATTLE langsung start
     * game, panel Free Battle NATIVE tampil sejak awal sambil
     * boot jalan di belakang (guest tidak dipause, Continue
     * ditahan sampai Mulai di panel native). Di sini hanya:
     * slot save default TERBARU diteruskan (panel native bisa
     * menggantinya sampai Mulai), intent ON, token sekali
     * jalan. Pilihan pemain/musuh/tempat/fullmax/Practice/AI
     * persisten freebattle_* dibaca panel native apa adanya,
     * tidak ditimpa di sini. Kembali di panel native = tutup
     * game ke launcher tanpa start battle. MAIN biasa tetap
     * manual tanpa panel/cover. */
    private void startFreeBattlePreload() {
        if (busy) return;
        if (!installed()) {
            toast(t("Import game dasar dulu, baru Free Battle.",
                    "Import the base game first, then Free Battle."));
            return;
        }
        FreeBattleStore store = new FreeBattleStore(fs);
        fbPendingSaveSlot = store.defaultSaveSlotId();
        try {
            settingsStore.setInt("freebattle_save_slot",
                    fbPendingSaveSlot);
            settingsStore.setInt("freebattle_active", 1);
            settingsStore.setInt("freebattle_pending_off", 0);
            settingsStore.setInt("freebattle_cpu_start", 0);
        } catch (Exception e) {
            Log.e(TAG, "freebattle preload snapshot", e);
            toast(t("Free Battle gagal: ", "Free Battle failed: ")
                    + e.getMessage());
            return;
        }
        Log.i(TAG, "freebattle preload: ketuk FREE BATTLE langsung "
                + "start, panel native sejak awal boot di belakang, "
                + "save-slot-default-terbaru=" + fbPendingSaveSlot
                + " (bisa diganti di panel sampai Mulai)");
        play(true);
    }

    private String aspectLabel() {
        String a = getSharedPreferences("senran", MODE_PRIVATE).getString("aspect", "asli");
        return "fullscreen".equals(a) ? t("Layar penuh lebih lebar", "Full screen, wider")
                : "21:9".equals(a) ? t("21:9 lebih lebar", "21:9 wider")
                : t("Asli 16:9", "Original 16:9");
    }

    private void showAspectSettings() {
        String[] labels = {
            t("Asli 16:9 (default) — tampilan asli, bar hitam di sisi layar lebar",
              "Original 16:9 (default) — original view, black bars on wide screens"),
            t("Layar penuh lebih lebar — pandangan melebar mengisi layar; menu dan info ikut melebar, video tetap 16:9",
              "Full screen, wider — the view widens to fill the screen; menus and info widen too, videos stay 16:9"),
            t("21:9 lebih lebar — pandangan melebar 21:9 tanpa gepeng; video tetap 16:9",
              "21:9 wider — the view widens to 21:9 with no squash; videos stay 16:9")
        };
        String curAspect = getSharedPreferences("senran", MODE_PRIVATE).getString("aspect", "asli");
        int current = "fullscreen".equals(curAspect) ? 1 : "21:9".equals(curAspect) ? 2 : 0;
        showStyled(new AlertDialog.Builder(this).setTitle(t("Lebar layar", "Screen width"))
                .setSingleChoiceItems(labels, current, (d, which) -> {
                    String choice = which == 1 ? "fullscreen" : which == 2 ? "21:9" : "asli";
                    writeSettingAsync(() -> settingsStore.exportAspectChoice(this, choice));
                    Toast.makeText(this, t("Lebar layar: ", "Screen width: ") + (which == 1 ? t("Layar penuh lebih lebar", "Full screen, wider") : which == 2 ? t("21:9 lebih lebar", "21:9 wider") : t("Asli 16:9", "Original 16:9")) + t(" dipakai mulai Main berikutnya.", " applies from the next Play."), Toast.LENGTH_LONG).show();
                    d.dismiss();
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private String hudLabel() {
        return getSharedPreferences("senran", MODE_PRIVATE).getBoolean("hud", true) ? t("Nyala", "On") : t("Mati", "Off");
    }

    private void showHudSettings() {
        String[] labels = {
            t("Nyala — panel kecil berisi prosesor, grafis, memori, daya, suhu, dan FPS",
              "On — small panel with processor, graphics, memory, power, temperature, and FPS"),
            t("Mati — tanpa info performa di layar",
              "Off — no performance info on screen")
        };
        int current = getSharedPreferences("senran", MODE_PRIVATE).getBoolean("hud", true) ? 0 : 1;
        showStyled(new AlertDialog.Builder(this).setTitle(t("Tampilkan info performa", "Show performance info"))
                .setSingleChoiceItems(labels, current, (d, which) -> {
                    writeSettingAsync(() -> settingsStore.exportHudChoice(this, which == 0));
                    Toast.makeText(this, t("Info performa ", "Performance info ") + (which == 0 ? t("nyala", "on") : t("mati", "off")) + t(" mulai Main berikutnya; pilihan di dalam game tetap menang.", " from the next Play; the in-game choice still wins."), Toast.LENGTH_LONG).show();
                    d.dismiss();
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private String presetValue() {
        return getSharedPreferences("senran", MODE_PRIVATE).getString("preset", "seimbang");
    }

    private String presetLabel() {
        if ("lowest".equals(presetValue())) return t("Paling ringan", "Lowest");
        if ("maksimal".equals(presetValue())) return t("Maksimal", "Maximum");
        if ("vita3k".equals(presetValue())) return t("Seperti Vita3K", "Vita3K-like");
        return "performa".equals(presetValue()) ? t("Performa", "Performance") : t("Seimbang", "Balanced");
    }

    /* Ringkasan isi tiap preset, ditampilkan sesudah memilih supaya jelas apa yang
     * dinyalakan/dimatikan/ditimpa. Harus sama persis dengan env di NativActivity. */
    private String presetSummary(String preset) {
        if ("lowest".equals(preset)) return t(
            "Preset paling ringan. Default ini ditulis sekali; sesudah itu tiap item bisa diubah satu-satu:\n"
            + "\u2022 Resolusi utama 1x, resolusi 3D saja 0,75x; menu dan tulisan tetap jelas.\n"
            + "\u2022 Efek dikurangi 0,5x, bayangan mati, resolusi mob biasa 50%.\n"
            + "\u2022 Penghalus tepi, Filter layar, penajaman, dan Framegen mati.\n"
            + "\u2022 Cache mapped nyala, Mode performa mati, log frame lambat mati.\n"
            + "Gambar 3D dan efek lebih lembut, tanpa bayangan. Kecepatan frame (FPS) tidak diubah preset ini.",
            "The lightest preset. These defaults are written once; afterwards each item can be changed on its own:\n"
            + "\u2022 Main resolution 1x, 3D-only resolution 0.75x; menus and text stay clear.\n"
            + "\u2022 Effects reduced at 0.5x, shadow off, ordinary mob resolution 50%.\n"
            + "\u2022 Edge smoothing, Screen filter, sharpening, and Framegen off.\n"
            + "\u2022 Cache mapped on, Performance mode off, slow-frame log off.\n"
            + "Softer 3D and effects, with no shadow. This preset does not change the frame rate (FPS).");
        if ("maksimal".equals(preset)) return t(
            "Tidak ada yang dipangkas:\n"
            + "\u2022 Resolusi utama 2x Full (1920x1080) untuk semua gambar.\n"
            + "\u2022 Efek penuh, bayangan asli, resolusi mob 100%, penghalus tepi dan penajaman nyala.\n"
            + "\u2022 Ketajaman tekstur miring paling tinggi.\n"
            + "\u2022 Kecepatan frame (FPS) dan frame tambahan mengikuti setting masing-masing.\n"
            + "Paling berat: FPS bisa turun saat banyak musuh atau efek.",
            "Nothing is cut:\n"
            + "\u2022 Main resolution 2x Full (1920x1080) for everything.\n"
            + "\u2022 Full effects, original shadow, mob resolution 100%, edge smoothing and sharpening on.\n"
            + "\u2022 Highest angled texture sharpness.\n"
            + "\u2022 Frame rate (FPS) and extra frames follow their own settings.\n"
            + "Heaviest: FPS can drop with many enemies or effects.");
        if ("vita3k".equals(preset)) return t(
            "Meniru tampilan Vita3K:\n"
            + "\u2022 Resolusi utama 2x Full (1920x1080).\n"
            + "\u2022 Penghalus tepi dan penajaman mati.\n"
            + "\u2022 Bayangan asli, resolusi mob 100%, ketajaman tekstur miring paling rendah.\n"
            + "\u2022 Kecepatan frame (FPS) dan frame tambahan mengikuti setting masing-masing.",
            "Mimics the Vita3K look:\n"
            + "\u2022 Main resolution 2x Full (1920x1080).\n"
            + "\u2022 Edge smoothing and sharpening off.\n"
            + "\u2022 Original shadow, mob resolution 100%, lowest angled texture sharpness.\n"
            + "\u2022 Frame rate (FPS) and extra frames follow their own settings.");
        if ("performa".equals(preset)) return t(
            "\u2022 Penghalus tepi dan penajaman dimatikan.\n"
            + "\u2022 Bayangan asli.\n"
            + "\u2022 Resolusi utama, kecepatan frame (FPS), dan frame tambahan mengikuti setting masing-masing.\n"
            + "Gambar akhir sedikit lebih sederhana demi kecepatan.",
            "\u2022 Edge smoothing and sharpening off.\n"
            + "\u2022 Original shadow.\n"
            + "\u2022 Main resolution, frame rate (FPS), and extra frames follow their own settings.\n"
            + "A slightly simpler final picture for speed.");
        return t(
            "\u2022 Kualitas gambar sama seperti setting masing-masing.\n"
            + "\u2022 Resolusi utama, bayangan, kecepatan frame (FPS), dan frame tambahan tidak ditimpa preset ini.",
            "\u2022 Picture quality follows each setting.\n"
            + "\u2022 Main resolution, shadow, frame rate (FPS), and extra frames are not overridden by this preset.");
    }

    /* Lowest/reset: writes the Lowest defaults once (applyLowest also
     * sets preset/render/shadow/aspect prefs). Re-applying overwrites the
     * individual Lowest-related choices, so it always confirms first. */
    private void confirmApplyLowest() {
        boolean already = "lowest".equals(presetValue());
        showStyled(new AlertDialog.Builder(this)
                .setTitle(already ? t("Reset ke Paling ringan?", "Reset to Lowest?")
                        : t("Pakai preset Paling ringan?", "Use the Lowest preset?"))
                .setMessage(presetSummary("lowest")
                        + t("\n\n" + (already
                                ? "Reset ini menerapkan ulang default dan menimpa pilihan terkait Paling ringan. Berlaku mulai Main berikutnya."
                                : "Default ditulis sekali sekarang; sesudah itu ubah tiap item satu-satu. Berlaku mulai Main berikutnya."),
                            "\n\n" + (already
                                ? "This reset reapplies the defaults and overwrites Lowest-related choices. Applies from the next Play."
                                : "Defaults are written once now; afterwards change each item on its own. Applies from the next Play.")))
                .setPositiveButton(already ? t("Reset ke Paling ringan", "Reset to Lowest")
                        : t("Pakai Paling ringan", "Use Lowest"), (d, w) -> {
                    writeSettingAsync(() -> settingsStore.applyLowest(this));
                    toast(t("Paling ringan diterapkan; berlaku mulai Main berikutnya.",
                            "Lowest applied; takes effect from the next Play."));
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private void showPresetSettings() {
        String[] labels = {
            t("Seimbang (default) — kualitas sama, setting masing-masing berlaku",
              "Balanced (default) — same quality, each setting applies"),
            t("Performa — filter gambar akhir dimatikan demi kecepatan",
              "Performance — final picture filters off for speed"),
            t("Maksimal — tanpa pangkas, resolusi 2x, paling berat",
              "Maximum — no cuts, 2x resolution, heaviest"),
            t("Seperti Vita3K — resolusi 2x, filter gambar akhir mati",
              "Vita3K-like — 2x resolution, final picture filters off"),
            t("Paling ringan — resolusi 1x dan 3D 0,75x, efek dikurangi, tanpa bayangan",
              "Lowest — 1x resolution and 3D 0.75x, reduced effects, no shadow")
        };
        String[] values = {"seimbang", "performa", "maksimal", "vita3k", "lowest"};
        String[] names = {t("Seimbang", "Balanced"), t("Performa", "Performance"), t("Maksimal", "Maximum"), t("Seperti Vita3K", "Vita3K-like"), t("Paling ringan", "Lowest")};
        int current = "performa".equals(presetValue()) ? 1 : "maksimal".equals(presetValue()) ? 2
                : "vita3k".equals(presetValue()) ? 3 : "lowest".equals(presetValue()) ? 4 : 0;
        showStyled(new AlertDialog.Builder(this).setTitle("Preset")
                .setSingleChoiceItems(labels, current, (d, which) -> {
                    if ("lowest".equals(values[which])) {
                        d.dismiss();
                        confirmApplyLowest();
                        return;
                    }
                    getSharedPreferences("senran", MODE_PRIVATE).edit()
                            .putString("preset", values[which]).apply();
                    d.dismiss();
                    showStyled(new AlertDialog.Builder(this).setTitle("Preset " + names[which])
                            .setMessage(presetSummary(values[which])
                                    + t("\n\nDipakai mulai Main berikutnya.", "\n\nApplies from the next Play."))
                            .setPositiveButton("OK", null));
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private void showGpuSettings() {
        if (busy) return;
        if (gpuFamily == null) { gpuFamily = drivers.deviceFamily(); gpuName = drivers.deviceName(); }
        boolean custom = gpuFamily != DriverPackage.UNKNOWN;
        menu.openPanel(() -> {
            java.util.List<PanelRow> rows = new ArrayList<>();
            if (!custom) {
                rows.add(new PanelRow(t("Driver sistem", "System driver"), t("Aktif sekarang", "Active now"), null));
                return new Panel(menuTitle(7),
                        t("Driver Vulkan kustom butuh perangkat ARM64 dengan GPU Qualcomm "
                                + "Adreno, Arm Mali, atau Samsung Xclipse.",
                          "Custom Vulkan drivers need an ARM64 device with a Qualcomm "
                                + "Adreno, Arm Mali, or Samsung Xclipse GPU."), 7, rows);
            }
            DriverStore.Driver active = drivers.selected();
            rows.add(new PanelRow(t("Driver sistem", "System driver"),
                    active == null ? t("Aktif sekarang", "Active now") : t("Bawaan HP", "Phone default"),
                    () -> {
                        if (!drivers.select(null))
                            toast(t("Pilihan driver GPU tidak bisa disimpan.", "Could not save the GPU driver selection."));
                        menu.refresh();
                    }));
            java.util.List<DriverStore.Driver> installed = drivers.list();
            for (DriverStore.Driver driver : installed) {
                rows.add(new PanelRow(driver.label,
                        active != null && active.id.equals(driver.id)
                                ? t("Aktif sekarang", "Active now") : t("Kustom", "Custom"),
                        () -> {
                            if (!drivers.select(driver))
                                toast(t("Pilihan driver GPU tidak bisa disimpan.", "Could not save the GPU driver selection."));
                            menu.refresh();
                        }));
            }
            rows.add(new PanelRow("Import ZIP", t("Driver kustom", "Custom driver"),
                    () -> choose(PICK_DRIVER)));
            if (!installed.isEmpty())
                rows.add(new PanelRow(t("Hapus…", "Remove…"), installed.size() + t(" terpasang", " installed"),
                        () -> removeDriver(installed)));
            String[] rec = DriverPackage.recommendation(gpuFamily, gpuName);
            return new Panel(menuTitle(7),
                    t(rec[0], rec[1])
                            + t(" Berlaku mulai Main berikutnya.", " Applies from the next Play."), 7, rows);
        });
    }

    private void removeDriver(List<DriverStore.Driver> installed) {
        String[] labels = installed.stream().map(driver -> driver.label).toArray(String[]::new);
        showStyled(new AlertDialog.Builder(this).setTitle(t("Hapus driver GPU", "Remove a GPU driver"))
                .setNegativeButton(t("Batal", "Cancel"), (d, which) -> showGpuSettings())
                .setItems(labels, (d, which) -> {
                    DriverStore.Driver driver = installed.get(which);
                    showStyled(new AlertDialog.Builder(this).setTitle(t("Hapus driver GPU?", "Remove GPU driver?"))
                            .setMessage(driver.label)
                            .setNegativeButton(t("Batal", "Cancel"), (confirm, button) -> showGpuSettings())
                            .setPositiveButton(t("Hapus", "Remove"), (confirm, button) -> {
                                if (!drivers.remove(driver)) toast(t("Driver GPU tidak bisa dihapus.", "Could not remove the GPU driver."));
                                showGpuSettings();
                            }));
                }));
    }

    private void toast(String message) {
        Toast.makeText(this, message, Toast.LENGTH_LONG).show();
    }

    private void importDriver(Uri uri) {
        setSettingsBusy(t("Mengimpor driver GPU...", "Importing GPU driver..."));
        new Thread(() -> {
            DriverStore.Driver installed = null;
            String error = null;
            try {
                installed = drivers.install(uri);
            } catch (Exception e) {
                Log.w(TAG, "Could not import GPU driver", e);
                error = t("Driver GPU tidak bisa diimport. ", "Could not import the GPU driver. ") + e.getMessage();
            }
            final DriverStore.Driver driver = installed;
            final String message = error;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                setSettingsBusy(null);
                if (message != null) {
                    showStyled(new AlertDialog.Builder(this).setTitle(t("Import driver GPU gagal", "GPU driver import failed")).setMessage(message)
                            .setPositiveButton("OK", (d, which) -> showGpuSettings()));
                    return;
                }
                if (!drivers.select(driver)) toast(t("Driver terpasang. Pilihan tidak bisa disimpan.", "Driver installed. Could not save the selection."));
                showGpuSettings();
            });
        }, "driver-import").start();
    }

    private void setSettingsBusy(String message) {
        busy = message != null;
        settings.setEnabled(!busy);
        pick.setEnabled(!busy);
        playButton.setEnabled(!busy);
        settings.setText(busy ? message : t("Pengaturan", "Settings"));
        if (menu != null) menu.refresh();
    }

    private void chooseDiagnosticDestination(int request) {
        boolean crashReport = request == SAVE_CRASH_REPORT;
        if (!crashReport && !DiagnosticsExport.hasLogs(fs.getParentFile())) {
            toast(t("Belum ada log sesi. Mulai game untuk membuat log.", "No session logs yet. Start the game to create a log."));
            return;
        }

        Intent save = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        save.addCategory(Intent.CATEGORY_OPENABLE);
        save.setType("application/zip");
        save.putExtra(Intent.EXTRA_TITLE, crashReport ? "nativ-crash-report.zip" : "nativ-session-logs.zip");
        try {
            startActivityForResult(save, request);
        } catch (ActivityNotFoundException e) {
            toast(t("Pemilih file Android tidak tersedia.", "Android's file picker is unavailable."));
        }
    }

    private void exportDiagnostics(Uri destination, boolean crashReport) {
        setSettingsBusy(crashReport ? t("Mengexport laporan crash...", "Exporting crash report...") : t("Mengexport log sesi...", "Exporting session logs..."));
        new Thread(() -> {
            boolean saved = false;
            try {
                DiagnosticsExport.save(getApplicationContext(), fs.getParentFile(), destination, crashReport);
                saved = true;
            } catch (Exception e) {
                Log.w(TAG, "Could not export diagnostics", e);
            }
            final boolean completed = saved;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                setSettingsBusy(null);
                if (completed) toast(crashReport ? t("Laporan crash tersimpan.", "Crash report saved.")
                        : t("Log sesi tersimpan.", "Session logs saved."));
                else toast(t("Export tidak bisa disimpan. Coba folder lain.", "Could not save the export. Try another folder."));
            });
        }, "diagnostics-export").start();
    }

    /* v97 Upload logs ke Drive. Folder komz/logs public reader-only:
     * HP sembarang tidak bisa menulis langsung. Bila endpoint pemilik
     * sudah dikonfigurasi, upload lewat endpoint itu; bila belum, hanya
     * fallback SAF untuk akun pemilik/writer (pilih folder logs sekali),
     * dan UI mengatakannya terus terang. Bundle = session log + perf CSV
     * terbaru + metadata; bundle lama HP yang sama dihapus sesudah sukses. */
    /* v181 Kirim log: dialog hanya "Kirim log?" Ya/Tidak,
     * fungsi sama seperti Upload log lama (endpoint/SAF).
     * Hasil singkat: Log terkirim / Gagal kirim log. */
    private void startLogUpload() {
        if (busy) return;
        showStyled(new AlertDialog.Builder(this)
                .setTitle(t("Kirim log?", "Send log?"))
                .setPositiveButton(t("Ya", "Yes"), (d, w) -> {
                    if (!DiagnosticsExport.hasLogs(fs.getParentFile())) {
                        toast(t("Gagal kirim log: belum ada log (main dulu sekali)",
                                "Could not send log: no log yet (play once first)"));
                        return;
                    }
                    if (LogUpload.endpointConfigured()
                            || LogUpload.savedTree(this) != null) {
                        uploadLogsNow(LogUpload.endpointConfigured()
                                ? null : LogUpload.savedTree(this));
                    } else {
                        try {
                            startActivityForResult(
                                    LogUpload.openTreeIntent(), PICK_LOGS_TREE);
                        } catch (ActivityNotFoundException e) {
                            toast(t("Gagal kirim log", "Could not send log"));
                        }
                    }
                })
                .setNegativeButton(t("Tidak", "No"), null));
    }

    private String logSettingsSummary() {
        String[] keys = {"render_scale", "render_scale_mode", "effect_scale", "lean_present",
                "post_aa", "frame_rate", "framegen", "aspect_ratio", "texture_budget_mb",
                "thread_mode", "osb_touch_mode", "osb_size", "osb_alpha"};
        StringBuilder b = new StringBuilder();
        b.append("preset=").append(getSharedPreferences("senran", MODE_PRIVATE)
                .getString("preset", "seimbang"));
        for (String k : keys) b.append(' ').append(k).append('=').append(settingsStore.get(k));
        return b.toString();
    }

    private void uploadLogsNow(Uri safTree) {
        setSettingsBusy(t("Mengirim log...", "Sending log..."));
        new Thread(() -> {
            boolean ok;
            String failReason = null;
            try {
                java.io.File bundle = LogUpload.buildBundle(
                        getApplicationContext(), fs.getParentFile(),
                        logSettingsSummary());
                try {
                    LogUpload.Result r = LogUpload.endpointConfigured()
                            ? LogUpload.uploadViaEndpoint(
                                    getApplicationContext(), bundle)
                            : LogUpload.uploadViaSaf(
                                    getApplicationContext(), safTree, bundle);
                    Log.i(TAG, "kirim log: terkirim " + r.path
                            + " deleted=" + r.deleted);
                    ok = true;
                } finally { bundle.delete(); }
            } catch (Exception e) {
                Log.w(TAG, "kirim log gagal", e);
                ok = false;
                failReason = LogUpload.failureReason(e);
            }
            final boolean sent = ok;
            final String reason = failReason;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                setSettingsBusy(null);
                if (sent) { toast(t("Log terkirim", "Log sent")); return; }
                /* vc200: alasan jelas + coba lagi (dulu cuma toast
                 * "Gagal kirim log" tanpa sebab). */
                showStyled(new AlertDialog.Builder(this)
                        .setTitle(t("Gagal kirim log", "Could not send log"))
                        .setMessage(reason)
                        .setPositiveButton(t("Coba lagi", "Retry"),
                                (d, w) -> uploadLogsNow(safTree))
                        .setNegativeButton(t("Tutup", "Close"), null));
            });
        }, "log-upload").start();
    }

    private void choose() {
        choose(PICK);
    }

    private void choose(int request) {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {"application/zip", "application/x-zip-compressed", "application/octet-stream"});
        startActivityForResult(i, request);
    }

    @Override
    protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        if (req == PICK_DRIVER && !busy) {
            if (res == RESULT_OK && data != null && data.getData() != null) importDriver(data.getData());
            else showGpuSettings();
        }
        if ((req == SAVE_LOGS || req == SAVE_CRASH_REPORT) && res == RESULT_OK && data != null && data.getData() != null) {
            exportDiagnostics(data.getData(), req == SAVE_CRASH_REPORT);
        }
        if (req == SAVE_SETTINGS_BACKUP && res == RESULT_OK && data != null && data.getData() != null && !busy) {
            exportSettingsBackup(data.getData());
        }
        if (req == PICK_SETTINGS_BACKUP && res == RESULT_OK && data != null && data.getData() != null && !busy) {
            readSettingsBackup(data.getData());
        }
        if (req == PICK_LOGS_TREE && res == RESULT_OK && data != null && data.getData() != null) {
            Uri tree = data.getData();
            try {
                getContentResolver().takePersistableUriPermission(tree,
                        Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            } catch (Exception ignored) { }
            LogUpload.saveTree(this, tree);
            uploadLogsNow(tree);
        }
        if (req == PICK && res == RESULT_OK && data != null && data.getData() != null) fromUri(data.getData());
        if ((req == PICK_PKG || req == PICK_WORK) && res == RESULT_OK && data != null && data.getData() != null)
            importerFileChosen(req, data.getData());
        if ((req == PICK_ADDON_PKG || req == PICK_ADDON_WORK) && res == RESULT_OK
                && data != null && data.getData() != null && !busy)
            addonFileChosen(req, data.getData());
        if (req == PICK_CHEATS && res == RESULT_OK && data != null && data.getData() != null)
            importCheatsFile(data.getData());
        if (req == PICK_MOD && res == RESULT_OK && data != null && data.getData() != null)
            importModFile(data.getData());
        if (req == PICK_ADDON_ZIP && res == RESULT_OK && data != null && data.getData() != null && !busy)
            importAddonZipFile(data.getData());
        if (req == PICK_ADDON_ZIP_WORK && res == RESULT_OK && data != null && data.getData() != null
                && !busy && pendingAddonZip != null) {
            Uri zip = pendingAddonZip;
            pendingAddonZip = null;
            importAddonZipFile(zip, data.getData());
        }
    }

    private void fromUri(Uri u) {
        long size = 0;
        try (Cursor c = getContentResolver().query(u, new String[] {OpenableColumns.SIZE}, null, null, null)) {
            if (c != null && c.moveToFirst() && !c.isNull(0)) size = c.getLong(0);
        } catch (Exception ignored) { }
        pick.setEnabled(false); bar.setVisibility(android.view.View.VISIBLE);
        text.setText(t("Mengimpor file game...", "Importing the game's files..."));
        unpack(u, size > 0 ? size : parseLong(info.get("bytes")));
    }

    private void fail(String why) {
        runOnUiThread(() -> {
            busy = false;
            settings.setEnabled(true);
            text.setText(why); bar.setVisibility(android.view.View.GONE);
            if (!"inside".equals(info.get("mode"))) { pick.setEnabled(true); pick.setVisibility(android.view.View.VISIBLE); }
        });
    }

    /* the zip (the APK's own when u is null) into fs/: nativ-data.txt first (its id must be this APK's), then app0/... */
    private void unpack(Uri u, long total) {
        busy = true;
        settings.setEnabled(false);
        new Thread(() -> {
            try {
                long need = parseLong(info.get("bytes"));
                if (new StatFs(fs.getParentFile().getPath()).getAvailableBytes() < need + (64L << 20)) {
                    fail(t("Ruang kosong tidak cukup: file game butuh ", "Not enough free space: the game's files need ") + (need >> 20) + " MB."); return;
                }
                fs.mkdirs();
                File app0 = new File(fs, "app0"), id = new File(fs, "app0.id");
                id.delete(); delete(app0);
                String base = fs.getCanonicalPath() + File.separator;
                long done = 0; byte[] buf = new byte[1 << 20]; boolean checked = false;
                try (InputStream raw = u == null ? getAssets().open("nativ-data/app0.zip") : getContentResolver().openInputStream(u);
                     ZipInputStream z = new ZipInputStream(raw)) {
                    for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                        String n = e.getName();
                        if (!checked) {
                            if (!n.equals("nativ-data.txt")) { fail(t("Itu bukan file data game hasil export Project Nativ.", "That isn't a data file of a game exported by Project Nativ.")); return; }
                            HashMap<String, String> d = new HashMap<>(); parse(read(new NonClosing(z)), d);
                            if (!String.valueOf(info.get("id")).equals(d.get("id"))) {
                                fail(t("File data itu milik ", "That data file belongs to ") + d.get("title")
                                    + t(" atau export lain darinya, bukan APK ini. Pilih ", " or another export of it, not to this APK. Choose ")
                                    + info.get("file") + "."); return;
                            }
                            checked = true; continue;
                        }
                        File f = new File(fs, n);
                        if (!f.getCanonicalPath().startsWith(base) || !n.startsWith("app0/")) { fail(t("File data berisi entri tak terduga: ", "The data file holds an unexpected entry: ") + n); return; }
                        if (e.isDirectory()) { f.mkdirs(); continue; }
                        f.getParentFile().mkdirs();
                        try (OutputStream out = new FileOutputStream(f)) {
                            for (int k; (k = z.read(buf)) > 0; ) {
                                out.write(buf, 0, k); done += k;
                                final int p = total > 0 ? (int) Math.min(1000, done * 1000 / total) : 0;
                                runOnUiThread(() -> bar.setProgress(p));
                            }
                        }
                    }
                }
                if (!checked) { fail(t("File data kosong.", "The data file is empty.")); return; }
                try (OutputStream out = new FileOutputStream(id)) { out.write((info.get("id") + "\n").getBytes(StandardCharsets.UTF_8)); }
                Log.i(TAG, "the game's files unpacked: " + (done >> 20) + " MB into " + fs);
                runOnUiThread(this::ready);
            } catch (Exception e) {
                Log.e(TAG, "unpacking the game's files", e);
                fail(t("File game tidak bisa diekstrak: ", "The game's files could not be unpacked: ") + e.getMessage());
            }
        }).start();
    }


    // ------------------------------------------------------------------
    // Mode importer: PKG + work.bin milik pemain didekripsi di perangkat.
    // ------------------------------------------------------------------

    private void chooseImporterFile(int request) {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        try {
            startActivityForResult(i, request);
        } catch (ActivityNotFoundException e) {
            toast(t("Pemilih file Android tidak tersedia.", "Android's file picker is unavailable."));
        }
    }

    private String displayName(Uri u) {
        try (Cursor c = getContentResolver().query(u, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst() && !c.isNull(0)) return c.getString(0);
        } catch (Exception ignored) { }
        return String.valueOf(u.getLastPathSegment());
    }

    private void importerFileChosen(int request, Uri u) {
        try {
            getContentResolver().takePersistableUriPermission(u, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (Exception ignored) { }
        if (request == PICK_PKG) {
            pkgUri = u;
            pkgName = displayName(u);
            pickPkg.setText("1. PKG: " + pkgName);
        } else {
            workUri = u;
            workName = displayName(u);
            pickWork.setText("2. work.bin: " + workName);
        }
        importButton.setEnabled(pkgUri != null && workUri != null && !busy);
        text.setText("PKG: " + (pkgName != null ? pkgName : t("belum dipilih", "not chosen yet"))
                + "\nwork.bin: " + (workName != null ? workName : t("belum dipilih", "not chosen yet"))
                + (pkgUri != null && workUri != null
                        ? t("\n\nSiap. Tekan \"3. Import dan dekripsi\". Siapkan ruang kosong sekitar 3,6 GB "
                                + "dan main sambil dicas; prosesnya beberapa menit.",
                            "\n\nReady. Press \"3. Import and decrypt\". Keep about 3.6 GB free "
                                + "and play while charging; the process takes a few minutes.")
                        : ""));
    }

    private void setImporterBusy(boolean value) {
        busy = value;
        pickPkg.setEnabled(!value);
        pickWork.setEnabled(!value);
        importButton.setEnabled(!value && pkgUri != null && workUri != null);
        settings.setEnabled(!value);
    }

    private byte[] readWorkBin(Uri work) throws Exception {
        try (InputStream in = getContentResolver().openInputStream(work)) {
            if (in == null) throw new Exception(t("work.bin tidak bisa dibuka.", "work.bin could not be opened."));
            java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            for (int k; (k = in.read(buf)) > 0; ) {
                out.write(buf, 0, k);
                if (out.size() > (1 << 20)) throw new Exception(t("File work.bin terlalu besar; pilih file 512 byte yang benar.", "The work.bin file is too large; choose the correct 512-byte file."));
            }
            return out.toByteArray();
        }
    }

    private PkgImporter.Source pkgSource(ParcelFileDescriptor pfd) {
        final java.io.FileDescriptor fd = pfd.getFileDescriptor();
        final long pkgLength = pfd.getStatSize();
        return new PkgImporter.Source() {
            @Override public long length() { return pkgLength; }
            @Override public void readFully(long offset, byte[] buf, int off, int len) throws java.io.IOException {
                ByteBuffer bb = ByteBuffer.wrap(buf, off, len);
                long pos = offset;
                while (bb.hasRemaining()) {
                    int k;
                    try {
                        k = Os.pread(fd, bb, pos);
                    } catch (android.system.ErrnoException e) {
                        throw new java.io.IOException(t("Gagal membaca PKG: ", "Failed reading the PKG: ") + e.getMessage());
                    }
                    if (k <= 0) throw new java.io.IOException(t("PKG terpotong saat dibaca.", "The PKG was truncated while reading."));
                    pos += k;
                }
            }
        };
    }

    private PkgImporter.Progress importProgress() {
        long[] lastUi = {0};
        return (done, total, stage) -> {
            long now = System.currentTimeMillis();
            if (now - lastUi[0] < 250 && done < total) return;
            lastUi[0] = now;
            int pct = total > 0 ? (int) (done * 100 / total) : 0;
            runOnUiThread(() -> {
                bar.setProgress(total > 0 ? (int) (done * 1000 / total) : 0);
                text.setText(stage + "... " + pct + "%\n"
                        + (done >> 20) + " / " + (total >> 20) + " MB");
            });
        };
    }

    private void runPkgImport() {
        if (busy || pkgUri == null || workUri == null) return;
        long need = parseLong(info.get("bytes"));
        try {
            long free = new StatFs(fs.getParentFile().getPath()).getAvailableBytes();
            if (free < need + (128L << 20)) {
                text.setText(t("Ruang kosong tidak cukup. Import butuh sekitar ",
                        "Not enough free space. The import needs about ")
                        + ((need + (128L << 20)) >> 20) + t(" MB kosong, tersedia ", " MB free, available ")
                        + (free >> 20) + " MB.");
                return;
            }
        } catch (Exception ignored) { }
        setImporterBusy(true);
        bar.setVisibility(android.view.View.VISIBLE);
        bar.setProgress(0);
        text.setText(t("Memverifikasi PKG dan work.bin...", "Verifying the PKG and work.bin..."));
        final Uri pkg = pkgUri, work = workUri;
        new Thread(() -> {
            File importing = new File(fs, "app0.importing");
            try {
                byte[] workBin;
                try (InputStream in = getContentResolver().openInputStream(work)) {
                    if (in == null) throw new Exception(t("work.bin tidak bisa dibuka.", "work.bin could not be opened."));
                    java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
                    byte[] buf = new byte[8192];
                    for (int k; (k = in.read(buf)) > 0; ) {
                        out.write(buf, 0, k);
                        if (out.size() > (1 << 20)) throw new Exception(t("File work.bin terlalu besar; pilih file 512 byte yang benar.", "The work.bin file is too large; choose the correct 512-byte file."));
                    }
                    workBin = out.toByteArray();
                }
                fs.mkdirs();
                delete(importing);
                long[] lastUi = {0};
                try (ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(pkg, "r")) {
                    if (pfd == null) throw new Exception(t("PKG tidak bisa dibuka.", "The PKG could not be opened."));
                    final java.io.FileDescriptor fd = pfd.getFileDescriptor();
                    final long pkgLength = pfd.getStatSize();
                    PkgImporter.Source source = new PkgImporter.Source() {
                        @Override public long length() { return pkgLength; }
                        @Override public void readFully(long offset, byte[] buf, int off, int len) throws java.io.IOException {
                            ByteBuffer bb = ByteBuffer.wrap(buf, off, len);
                            long pos = offset;
                            while (bb.hasRemaining()) {
                                int k;
                                try {
                                    k = Os.pread(fd, bb, pos);
                                } catch (android.system.ErrnoException e) {
                                    throw new java.io.IOException(t("Gagal membaca PKG: ", "Failed reading the PKG: ") + e.getMessage());
                                }
                                if (k <= 0) throw new java.io.IOException(t("PKG terpotong saat dibaca.", "The PKG was truncated while reading."));
                                pos += k;
                            }
                        }
                    };
                    PkgImporter.importPkg(source, workBin, importing, (done, total, stage) -> {
                        long now = System.currentTimeMillis();
                        if (now - lastUi[0] < 250 && done < total) return;
                        lastUi[0] = now;
                        int pct = total > 0 ? (int) (done * 100 / total) : 0;
                        runOnUiThread(() -> {
                            bar.setProgress(total > 0 ? (int) (done * 1000 / total) : 0);
                            text.setText(stage + "... " + pct + "%\n"
                                    + (done >> 20) + " / " + (total >> 20) + " MB");
                        });
                    });
                }
                File app0 = new File(fs, "app0");
                delete(app0);
                if (!importing.renameTo(app0)) throw new Exception(t("Hasil import tidak bisa dipasang ke folder game.", "The import result could not be installed into the game folder."));
                try (OutputStream out = new FileOutputStream(new File(fs, "app0.id"))) {
                    out.write((info.get("id") + "\n").getBytes(StandardCharsets.UTF_8));
                }
                Log.i(TAG, "PKG imported and decrypted into " + app0);
                runOnUiThread(() -> {
                    setImporterBusy(false);
                    if (languagePref()) {
                        // File hasil import masih English asli; pasang lagi patch
                        // Bahasa Indonesia. Gagal patch != gagal import.
                        toast(t("Import selesai. Memasang patch Bahasa Indonesia…", "Import finished. Installing the Indonesian patch…"));
                        runLanguageChange(true, true);
                    } else {
                        ready();
                        refreshLanguageCacheAsync();
                        toast(t("Import selesai. Selamat bermain!", "Import finished. Enjoy the game!"));
                    }
                });
            } catch (Exception e) {
                Log.e(TAG, "importing the PKG", e);
                delete(importing);
                String message = e.getMessage() != null ? e.getMessage() : String.valueOf(e);
                runOnUiThread(() -> {
                    setImporterBusy(false);
                    bar.setVisibility(android.view.View.GONE);
                    text.setText(t("Import gagal: ", "Import failed: ") + message
                            + t("\n\nPeriksa lagi PKG (US PCSE00787 v1.00) dan work.bin pasangannya, lalu coba lagi.",
                                "\n\nCheck the PKG (US PCSE00787 v1.00) and its matching work.bin, then try again."));
                });
            }
        }, "pkg-import").start();
    }

    private static void delete(File f) {
        File[] l = f.listFiles();
        if (l != null) for (File c : l) delete(c);
        f.delete();
    }


    /* v49: panel setting ala Storm di dalam launcher (bukan AlertDialog
     * polos): judul besar miring, baris label kiri / nilai kanan di kartu
     * liquid glass, deskripsi + petunjuk di bawah, BACK untuk kembali.
     * Isi panel dibangun ulang tiap menu.refresh() supaya nilai (render,
     * driver, bahasa, versi) selalu mutakhir sesudah dialog turunan tutup. */
    private interface PanelSupplier { Panel build(); }

    private static final class PanelRow {
        final String label;
        final String value;
        final Runnable action;   // null = baris info saja
        PanelRow(String label, String value, Runnable action) {
            this.label = label; this.value = value; this.action = action;
        }
    }

    private static final class Panel {
        final String title;
        final String desc;
        final int colorIndex;
        final java.util.List<PanelRow> rows;
        Panel(String title, String desc, int colorIndex,
              java.util.List<PanelRow> rows) {
            this.title = title; this.desc = desc;
            this.colorIndex = colorIndex; this.rows = rows;
        }
    }

    /* v45 kartu menu vertikal, v47 video background, v120 tema plate
     * sakura emas/merah sesuai mockup Nelliel: judul kiri atas, spek
     * plate chevron kanan atas, MAIN plate besar terpilih + plate kecil
     * GRAFIK..SISTEM kolom kiri, Miyabi/video tetap terlihat di kanan,
     * petunjuk + bar geser/ketuk di bawah. Tekstur dari sheet kiriman
     * Nelliel, di-crop jadi assets/launcher/plate_*.png dkk. Menu hanya
     * fitur yang benar ada: Play, Graphics, Performance, Display, Mods,
     * Controls, Language, Driver, System (export/import). */
    private final class CardMenuView extends View {
        private final int titleCount = 9;   /* v197 MAIN..SISTEM, MODS + DRIVER menu utama */
        /* Aksen per menu (fallback plate + indikator scroll): crimson,
         * emas, sakura, gading, perunggu. */
        private final int[][] colors = {
            {196, 30, 42}, {178, 24, 38}, {212, 175, 55}, {232, 184, 75},
            {244, 143, 177}, {245, 240, 230}, {219, 112, 147},
            {176, 141, 87}, {196, 30, 42}};
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        /* v120 tekstur plate; null bila aset gagal dimuat -> fallback
         * gambar prosedural, menu tetap berfungsi. */
        /* v189 logo gambar kiriman Nelliel, diekstrak transparan dari
         * latar putihnya (assets/launcher/logo.png); teks judul lama
         * yang tumpang tindih dengan logo dihapus dari header. */
        private final Bitmap logo = loadLauncherBitmap("launcher/logo.png");
        private final Bitmap plateMain = loadLauncherBitmap("launcher/plate_main.png");
        private final Bitmap plateSmall = loadLauncherBitmap("launcher/plate_small.png");
        private final Bitmap plateChevron = loadLauncherBitmap("launcher/plate_chevron.png");
        private final Bitmap sakuraGold = loadLauncherBitmap("launcher/sakura_gold.png");
        private final Bitmap petals = loadLauncherBitmap("launcher/petals.png");
        private final Bitmap dividerGold = loadLauncherBitmap("launcher/divider_gold.png");
        private final Bitmap goldBar = loadLauncherBitmap("launcher/gold_bar.png");

        private Bitmap loadLauncherBitmap(String asset) {
            try (InputStream in = getContext().getAssets().open(asset)) {
                return BitmapFactory.decodeStream(in);
            } catch (Exception e) {
                Log.w(TAG, "tekstur launcher tidak termuat: " + asset, e);
                return null;
            }
        }
        private float offset;          // dalam satuan kartu, 0 = PLAY terpilih
        private float velocity;
        private float downY, lastY, downX;
        private long lastTime;
        private boolean dragging, moved;
        private final int touchSlop = ViewConfiguration.get(getContext()).getScaledTouchSlop();
        private final RectF[] rowRects = new RectF[titleCount];
        private int pressedRow = -1;
        /* Panel setting (null = daftar menu utama). */
        private Panel panel;
        private PanelSupplier panelSupplier;
        private float panelScroll;
        private float panelMaxScroll;
        private int panelFocus;
        private int pressedPanelRow = -1;
        private final RectF backRect = new RectF();
        private final java.util.List<RectF> panelRowRects = new java.util.ArrayList<>();

        CardMenuView(android.content.Context c) {
            super(c);
            setFocusable(true);
            paint.setFilterBitmap(true);
            for (int i = 0; i < rowRects.length; i++) rowRects[i] = new RectF();
        }

        void refresh() {
            if (panelSupplier != null) panel = panelSupplier.build();
            invalidate();
        }

        void openPanel(PanelSupplier supplier) {
            panelSupplier = supplier;
            panel = supplier.build();
            panelScroll = 0;
            panelFocus = 0;
            pressedPanelRow = -1;
            invalidate();
        }

        void closePanel() {
            panel = null;
            panelSupplier = null;
            pressedPanelRow = -1;
            invalidate();
        }

        boolean panelOpen() { return panel != null; }

        /* v197 subtitle plate terpilih sejajar urutan menu MAIN,
         * GRAFIK, PERFORMA, TAMPILAN, MODS, KONTROL, BAHASA, DRIVER,
         * SISTEM.
         * MAIN dinamis dari setting: render + FPS + Layar/Hor+.
         * Subtitle MODS statis (tanpa IO daftar mod per frame onDraw). */
        private String subtitle(int i) {
            switch (i) {
                case 0: return renderLabel() + "  ·  " + fpsLabel() + "  ·  " + aspectLabel();
                case 1: return renderLabel() + "  ·  " + t("Bayangan ", "Shadow ") + shadowLabel();
                case 2: return presetLabel() + "  ·  " + t("Info performa ", "Performance info ") + hudLabel();
                case 3: return aspectLabel();
                case 4: return t("Prioritas global  ·  grup karakter", "Global priority  ·  character groups");
                case 5: return "Emulator / Macro / Mobile  ·  " + macroSummaryLabel();
                case 6: return "UI " + (uiEnglish() ? "English" : "Indonesia")
                        + "  ·  " + t("Game ", "Game ") + languageLabelCache;
                case 7: return driverLabel();
                default: return t("Kirim log  ·  update/DLC  ·  ", "Send log  ·  update/DLC  ·  ") + versionLabel();
            }
        }
        private String hint(int i) {
            switch (i) {
                case 0: return t("Mulai game dengan setting sekarang.", "Start the game with the current settings.");
                case 1: return t("Resolusi, efek, dan bayangan. Preset ada di PERFORMA.", "Resolution, effects, and shadow. The preset is in PERFORMANCE.");
                case 2: return t("Preset dan info performa.", "Preset and performance info.");
                case 3: return t("Lebar layar, Filter layar, dan cheat.", "Screen width, Screen filter, and cheats.");
                case 4: return t("Mod .zip: nyala/mati, prioritas global (geser \u2261), hapus.", "Mod .zips: on/off, global priority (drag \u2261), delete.");
                case 5: return t("Mode tombol, macro kustom, dan touchscreen Vita.", "Button modes, custom macros, and Vita touchscreen.");
                case 6: return t("Bahasa UI launcher, teks game, dan menu dalam game.", "Launcher UI, game text, and in-game menu language.");
                case 7: return t("Driver Vulkan: sistem atau kustom (import ZIP). Berlaku Main berikutnya.", "Vulkan driver: system or custom (import ZIP). Applies from the next Play.");
                default: return t("Kirim log, update/DLC, dan versi.", "Send log, update/DLC, and version.");
            }
        }

        /* Aksen brush miring ala Storm: pita warna memudar ke kanan. */
        private void brush(Canvas cv, float x, float y, float width, float height,
                           int[] col, float alpha) {
            float slant = height * 0.9f;
            Path p = new Path();
            p.moveTo(x, y);
            p.lineTo(x + width, y);
            p.lineTo(x + width - slant, y + height);
            p.lineTo(x - slant * 0.4f, y + height);
            p.close();
            paint.setStyle(Paint.Style.FILL);
            paint.setShader(new LinearGradient(x, 0, x + width, 0,
                    Color.argb((int) (alpha * 215), col[0], col[1], col[2]),
                    Color.argb(0, col[0], col[1], col[2]), Shader.TileMode.CLAMP));
            cv.drawPath(p, paint);
            paint.setShader(null);
        }

        /* v120 gambar plate tekstur 3-slice: cap kiri/kanan (ornamen
         * sakura/merah/play) diskala mengikuti tinggi plate supaya tidak
         * melar, tengah polos yang meregang. leftCap/rightCap = lebar cap
         * di piksel sumber. Alpha 0..255. */
        private void drawPlate(Canvas cv, Bitmap bmp, RectF r, int alpha,
                               float leftCap, float rightCap) {
            if (bmp == null || alpha <= 0) return;
            float scale = r.height() / bmp.getHeight();
            float dl = Math.min(leftCap * scale, r.width() * 0.45f);
            float dr = Math.min(rightCap * scale, r.width() * 0.45f);
            int sl = Math.round(leftCap), sr = bmp.getWidth() - Math.round(rightCap);
            paint.setStyle(Paint.Style.FILL);
            paint.setShader(null);
            paint.setAlpha(alpha);
            cv.drawBitmap(bmp, new Rect(0, 0, sl, bmp.getHeight()),
                    new RectF(r.left, r.top, r.left + dl, r.bottom), paint);
            cv.drawBitmap(bmp, new Rect(sl, 0, sr, bmp.getHeight()),
                    new RectF(r.left + dl, r.top, r.right - dr, r.bottom), paint);
            cv.drawBitmap(bmp, new Rect(sr, 0, bmp.getWidth(), bmp.getHeight()),
                    new RectF(r.right - dr, r.top, r.right, r.bottom), paint);
            paint.setAlpha(255);
        }

        /* Divider emas: sakura tengah dipertahankan aspeknya, garis
         * kiri/kanan yang meregang. */
        private void drawDivider(Canvas cv, RectF r, int alpha) {
            if (dividerGold == null || alpha <= 0) return;
            int sw = dividerGold.getWidth(), sh = dividerGold.getHeight();
            int cl = Math.round(sw * 0.44f), cr = Math.round(sw * 0.56f);
            float dc = Math.min((cr - cl) * r.height() / sh, r.width() * 0.5f);
            float cx = r.centerX();
            paint.setStyle(Paint.Style.FILL);
            paint.setShader(null);
            paint.setAlpha(alpha);
            cv.drawBitmap(dividerGold, new Rect(0, 0, cl, sh),
                    new RectF(r.left, r.top, cx - dc / 2f, r.bottom), paint);
            cv.drawBitmap(dividerGold, new Rect(cl, 0, cr, sh),
                    new RectF(cx - dc / 2f, r.top, cx + dc / 2f, r.bottom), paint);
            cv.drawBitmap(dividerGold, new Rect(cr, 0, sw, sh),
                    new RectF(cx + dc / 2f, r.top, r.right, r.bottom), paint);
            paint.setAlpha(255);
        }

        private void drawBitmapFit(Canvas cv, Bitmap bmp, RectF r, int alpha) {
            if (bmp == null || alpha <= 0) return;
            paint.setStyle(Paint.Style.FILL);
            paint.setShader(null);
            paint.setAlpha(alpha);
            cv.drawBitmap(bmp, null, r, paint);
            paint.setAlpha(255);
        }

        /* Fallback plate prosedural bila tekstur aset tidak termuat:
         * arang gradasi + strip crimson kiri + tepi emas. */
        private void drawPlateFallback(Canvas cv, RectF r, float alpha) {
            float d = getResources().getDisplayMetrics().density;
            paint.setStyle(Paint.Style.FILL);
            paint.setShader(new LinearGradient(r.left, r.top, r.left, r.bottom,
                    Color.argb((int) (alpha * 238), 74, 68, 64),
                    Color.argb((int) (alpha * 238), 40, 36, 34), Shader.TileMode.CLAMP));
            cv.drawRoundRect(r, 10 * d, 10 * d, paint);
            paint.setShader(null);
            paint.setColor(Color.argb((int) (alpha * 255), 178, 24, 38));
            cv.drawRoundRect(new RectF(r.left, r.top, r.left + r.height() * 0.30f, r.bottom),
                    10 * d, 10 * d, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(Math.max(1f, 1.2f * d));
            paint.setColor(Color.argb((int) (alpha * 220), 212, 175, 55));
            cv.drawRoundRect(r, 10 * d, 10 * d, paint);
            paint.setStyle(Paint.Style.FILL);
        }

        private String fit(String s, float maxW) {
            if (s == null) return "";
            if (paint.measureText(s) <= maxW) return s;
            while (s.length() > 1 && paint.measureText(s + "…") > maxW)
                s = s.substring(0, s.length() - 1);
            return s + "…";
        }

        private java.util.List<String> wrap(String s, float maxW, int maxLines) {
            java.util.List<String> lines = new java.util.ArrayList<>();
            StringBuilder line = new StringBuilder();
            for (String word : s.split("\\s+")) {
                String trial = line.length() == 0 ? word : line + " " + word;
                if (paint.measureText(trial) <= maxW || line.length() == 0) {
                    line.setLength(0); line.append(trial);
                } else {
                    lines.add(line.toString());
                    line.setLength(0); line.append(word);
                    if (lines.size() == maxLines) break;
                }
            }
            if (lines.size() < maxLines && line.length() > 0) lines.add(line.toString());
            if (lines.size() == maxLines) lines.set(maxLines - 1, fit(lines.get(maxLines - 1), maxW));
            return lines;
        }

        @Override protected void onDraw(Canvas cv) {
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            int ci = panel != null ? panel.colorIndex
                    : Math.max(0, Math.min(titleCount - 1, Math.round(offset)));
            int[] c = colors[ci];
            if (bgVideoActive()) {
                /* v120 scrim ringan saja: plate tekstur sudah opak, video
                 * dan Miyabi di kanan tetap terang seperti mockup. Scrim
                 * kiri/atas hanya membantu judul + petunjuk terbaca. */
                paint.setStyle(Paint.Style.FILL);
                paint.setShader(new LinearGradient(0, 0, w * 0.50f, 0,
                        Color.argb(128, 24, 17, 13), Color.argb(0, 24, 17, 13), Shader.TileMode.CLAMP));
                cv.drawRect(0, 0, w * 0.50f, h, paint);
                paint.setShader(new LinearGradient(0, 0, 0, h * 0.20f,
                        Color.argb(84, 24, 17, 13), Color.argb(0, 24, 17, 13), Shader.TileMode.CLAMP));
                cv.drawRect(0, 0, w, h * 0.20f, paint);
                paint.setShader(new LinearGradient(0, h * 0.80f, 0, h,
                        Color.argb(0, 24, 17, 13), Color.argb(120, 24, 17, 13), Shader.TileMode.CLAMP));
                cv.drawRect(0, h * 0.80f, w, h * 0.20f, paint);
                paint.setShader(null);
            } else {
                paint.setShader(new LinearGradient(0, 0, w, h,
                        Color.rgb(22, 16, 13),
                        Color.rgb(c[0] / 4, c[1] / 4, c[2] / 4), Shader.TileMode.CLAMP));
                cv.drawRect(0, 0, w, h, paint);
                paint.setShader(null);
            }
            /* Kelopak sakura dekoratif kanan bawah (di atas video, di
             * bawah plate/footer). */
            if (petals != null) {
                float pw = w * 0.140f, ph = pw * petals.getHeight() / petals.getWidth();
                drawBitmapFit(cv, petals,
                        new RectF(w - pw - w * 0.012f, h * 0.925f - ph, w - w * 0.012f, h * 0.925f),
                        90);
            }
            drawHeader(cv, w, h);
            if (panel != null) drawPanel(cv, w, h);
            else drawMain(cv, w, h);
        }

        private float marginX(float w) {
            return Math.max(22 * getResources().getDisplayMetrics().density, w * 0.038f);
        }

        private void drawHeader(Canvas cv, float w, float h) {
            float d = getResources().getDisplayMetrics().density;
            float x = marginX(w);
            /* v189 header persis gambaran Nelliel: logo gambar
             * (SENRAN KAGURA + ESTIVAL VERSUS di dalam gambarnya)
             * kiri atas, TANPA teks judul tambahan yang tumpang
             * tindih; di bawah logo satu baris rapi PORT NATIVE.
             * Logo lebar 0,186w (aspek gambar dipertahankan, tidak
             * gepeng), mulai sedikit di kiri margin plate. */
            float logoW = w * 0.186f;
            float logoH = logo != null
                    ? logoW * logo.getHeight() / logo.getWidth()
                    : h * 0.170f;
            float logoX = x - 6 * d, logoY = h * 0.004f;
            if (logo != null) {
                drawBitmapFit(cv, logo,
                        new RectF(logoX, logoY, logoX + logoW, logoY + logoH), 255);
            } else {
                /* Fallback aset hilang: satu judul teks saja. */
                paint.setShadowLayer(5 * d, 0, 2 * d, Color.argb(175, 0, 0, 0));
                paint.setColor(Color.WHITE);
                paint.setTypeface(Typeface.create("sans-serif-black", Typeface.BOLD_ITALIC));
                paint.setTextSize(h * 0.046f); paint.setLetterSpacing(0.01f);
                cv.drawText("SENRAN KAGURA", x, h * 0.095f, paint);
                paint.setTextSize(h * 0.034f);
                cv.drawText("ESTIVAL VERSUS", x, h * 0.150f, paint);
                paint.setLetterSpacing(0f);
            }
            paint.setShadowLayer(4 * d, 0, 1.5f * d, Color.argb(180, 0, 0, 0));
            paint.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
            paint.setTextSize(h * 0.019f);
            paint.setLetterSpacing(0.14f);
            paint.setColor(Color.argb(242, 255, 255, 255));
            cv.drawText(t("PORT NATIVE  ·  PCSE00787", "NATIVE PORT  ·  PCSE00787"),
                    x, logoY + logoH + h * 0.032f, paint);
            paint.setLetterSpacing(0f);
            /* Ringkasan kanan atas di plate chevron (bleed ke tepi
             * kanan seperti gambaran) + Driver di bawahnya rata
             * kanan. Dinamis dari setting: render + FPS; driver
             * sistem/kustom yang terpilih. */
            String info1 = renderLabel() + "  ·  " + fpsLabel();
            String info2 = "Driver: " + driverLabel();
            paint.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
            paint.setTextSize(h * 0.021f);
            float right = w - marginX(w) * 0.82f;
            String info1Fit = fit(info1, w * 0.30f);
            float plateW = Math.min(w * 0.36f,
                    Math.max(w * 0.205f, paint.measureText(info1Fit) + 96 * d));
            RectF chev = new RectF(w - plateW, h * 0.034f, w + 8 * d, h * 0.082f);
            if (plateChevron != null) drawPlate(cv, plateChevron, chev, 238, 150, 40);
            else drawPlateFallback(cv, chev, 0.93f);
            paint.setColor(Color.WHITE);
            cv.drawText(info1Fit, right - paint.measureText(info1Fit), h * 0.066f, paint);
            paint.setTypeface(Typeface.DEFAULT);
            paint.setColor(Color.argb(228, 255, 255, 255));
            paint.setTextSize(h * 0.018f);
            String info2Fit = fit(info2, w * 0.34f);
            cv.drawText(info2Fit, right - paint.measureText(info2Fit), h * 0.112f, paint);
            paint.setShadowLayer(0, 0, 0, 0);
        }

        /* v120 footer mockup: petunjuk berikon sakura emas di atas bar
         * bawah arang bergaris emas; teks aksi emas di dalam bar.
         * desc maks 3 baris (panel), baris terakhir di 0,902h. */
        private void drawFooter(Canvas cv, float w, float h, String desc, String action) {
            float d = getResources().getDisplayMetrics().density;
            float x = marginX(w);
            float barTop = h * 0.930f;
            paint.setStyle(Paint.Style.FILL);
            paint.setShader(null);
            paint.setColor(Color.argb(218, 30, 26, 24));
            cv.drawRect(0, barTop, w, h, paint);
            if (goldBar != null)
                drawBitmapFit(cv, goldBar, new RectF(0, barTop - h * 0.004f, w, barTop + h * 0.004f), 255);
            else {
                paint.setColor(GOLD);
                cv.drawRect(0, barTop, w, barTop + Math.max(1f, 1.2f * d), paint);
            }
            paint.setShadowLayer(4 * d, 0, 1.5f * d, Color.argb(180, 0, 0, 0));
            paint.setTypeface(Typeface.DEFAULT);
            paint.setTextSize(h * 0.021f);
            paint.setColor(Color.argb(245, 255, 255, 255));
            float iconS = h * 0.030f;
            float textX = x + iconS + 12 * d;
            java.util.List<String> descLines = wrap(desc, w * 0.60f, 3);
            float firstBaseline = h * 0.898f - (descLines.size() - 1) * h * 0.030f;
            drawBitmapFit(cv, sakuraGold,
                    new RectF(x, firstBaseline - iconS * 0.82f, x + iconS, firstBaseline + iconS * 0.18f),
                    255);
            for (int i = 0; i < descLines.size(); i++)
                cv.drawText(descLines.get(i), textX, firstBaseline + i * h * 0.030f, paint);
            paint.setShadowLayer(0, 0, 0, 0);
            paint.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
            paint.setTextSize(h * 0.017f); paint.setLetterSpacing(0.14f);
            paint.setColor(GOLD);
            String actionFit = fit(action, w - x * 2);
            cv.drawText(actionFit, x, barTop + (h - barTop) * 0.62f, paint);
            paint.setLetterSpacing(0f);
        }

        private void drawMain(Canvas cv, float w, float h) {
            float d = getResources().getDisplayMetrics().density;
            float x0 = marginX(w);
            /* v189 geometri gambaran: plate kecil ~0,205w, plate
             * terpilih (MAIN) membesar ~0,37w dan ~2,25x tinggi plate
             * kecil di bawah logo+PORT; semua menu tetap terlihat,
             * geser/ketuk sama seperti sebelumnya. Miyabi/video di
             * kanan tidak tertutup plate. */
            float smallW = w * 0.205f;
            float mainW = w * 0.370f;
            float top = h * 0.250f, bottom = h * 0.820f;
            float[] weights = new float[titleCount];
            float total = 0;
            for (int i = 0; i < titleCount; i++) {
                float focus = Math.max(0f, 1f - Math.abs(i - offset));
                weights[i] = 1f + 1.25f * focus;
                total += weights[i];
            }
            float unit = (bottom - top) / total;
            float gap = h * 0.010f;
            float y = top;
            int ci = Math.max(0, Math.min(titleCount - 1, Math.round(offset)));
            for (int i = 0; i < titleCount; i++) {
                float rowH = unit * weights[i];
                float focus = Math.max(0f, 1f - Math.abs(i - offset));
                float rowW = smallW + (mainW - smallW) * focus;
                RectF r = new RectF(x0, y + gap / 2f, x0 + rowW, y + rowH - gap / 2f);
                rowRects[i].set(r);
                /* Bayangan lembut di bawah plate. */
                paint.setStyle(Paint.Style.FILL);
                paint.setShader(null);
                paint.setColor(Color.argb(42, 0, 0, 0));
                cv.drawRoundRect(new RectF(r.left, r.top + 3 * d, r.right, r.bottom + 3 * d),
                        12 * d, 12 * d, paint);
                int plateAlpha = (int) (226 + 20 * focus);   /* tembus tipis seperti gambaran */
                if (plateSmall != null) drawPlate(cv, plateSmall, r, plateAlpha, 190, 200);
                else drawPlateFallback(cv, r, plateAlpha / 255f);
                /* Plate MAIN (strip merah + play) memudar masuk mengikuti
                 * fokus, jadi transisi geser tetap mulus. */
                if (focus > 0.02f && plateMain != null)
                    drawPlate(cv, plateMain, r, (int) (focus * 246), 320, 280);
                if (pressedRow == i) {
                    paint.setColor(Color.argb(34, 255, 244, 214));
                    cv.drawRoundRect(r, 12 * d, 12 * d, paint);
                }
                float titleSize = h * (0.027f + 0.023f * focus);
                /* Judul plate kecil mulai sesudah ornamen sakura kiri
                 * (~28,5% lebar), judul terpilih dekat strip merah
                 * (~8,9% lebar MAIN) seperti gambaran. */
                float titleX = r.left + r.width() * (0.285f - 0.196f * focus);
                float titleBaseline = focus > 0.35f
                        ? r.top + r.height() * 0.47f
                        : r.centerY() + titleSize * 0.36f;
                paint.setShadowLayer(4 * d, 0, 1.5f * d, Color.argb(170, 0, 0, 0));
                paint.setColor(Color.WHITE);
                paint.setTypeface(Typeface.create("sans-serif-black", Typeface.BOLD_ITALIC));
                paint.setTextSize(titleSize);
                String title = fit(menuTitle(i), r.right - titleX - r.width() * 0.16f);
                cv.drawText(title, titleX, titleBaseline, paint);
                if (focus > 0.35f) {
                    /* Strip subtitle crimson seperti mockup MAIN. */
                    paint.setShadowLayer(0, 0, 0, 0);
                    paint.setTypeface(Typeface.DEFAULT);
                    paint.setTextSize(h * 0.020f);
                    String sub = fit(subtitle(i), r.width() * 0.62f);
                    float stripW = Math.min(r.width() * 0.66f, paint.measureText(sub) + 34 * d);
                    RectF strip = new RectF(titleX - 14 * d, titleBaseline + h * 0.012f,
                            titleX - 14 * d + stripW, titleBaseline + h * 0.047f);
                    paint.setShader(new LinearGradient(strip.left, 0, strip.right, 0,
                            Color.argb((int) (focus * 238), 178, 24, 38),
                            Color.argb((int) (focus * 190), 120, 12, 24), Shader.TileMode.CLAMP));
                    cv.drawRoundRect(strip, 4 * d, 4 * d, paint);
                    paint.setShader(null);
                    paint.setColor(Color.argb((int) (focus * 255), 255, 255, 255));
                    cv.drawText(sub, titleX + 2 * d, strip.centerY() + h * 0.0075f, paint);
                    if (plateMain == null) {
                        paint.setTextSize(h * 0.024f);
                        cv.drawText("▶", r.right - 42 * d, titleBaseline, paint);
                    }
                }
                paint.setShadowLayer(0, 0, 0, 0);
                y += rowH;
            }
            drawFooter(cv, w, h, hint(ci),
                    busy ? t("TUNGGU…", "WAIT…")
                            : t("GESER UNTUK PILIH     KETUK MENU TERPILIH UNTUK MASUK",
                                "SWIPE TO CHOOSE     TAP THE SELECTED MENU TO ENTER"));
        }

        private void drawPanel(Canvas cv, float w, float h) {
            float d = getResources().getDisplayMetrics().density;
            float x0 = marginX(w);
            float colW = w * 0.455f;
            int[] col = colors[panel.colorIndex];
            /* BACK + judul panel. */
            backRect.set(x0 - 8 * d, h * 0.240f, x0 + 130 * d, h * 0.290f);
            paint.setShadowLayer(4 * d, 0, 1.5f * d, Color.argb(180, 0, 0, 0));
            paint.setColor(GOLD);
            paint.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
            paint.setTextSize(h * 0.020f); paint.setLetterSpacing(0.22f);
            cv.drawText(t("‹ KEMBALI", "‹ BACK"), x0, h * 0.276f, paint);
            paint.setLetterSpacing(0f);
            paint.setTypeface(Typeface.create("sans-serif-black", Typeface.BOLD_ITALIC));
            paint.setTextSize(h * 0.047f);
            paint.setColor(Color.WHITE);
            float titleX = x0; /* vc201 Nelliel: label nomor menu (01 dst) dihapus semua panel */
            String title = fit(panel.title, colW);
            cv.drawText(title, titleX, h * 0.346f, paint);
            if (dividerGold != null)
                drawDivider(cv, new RectF(titleX, h * 0.354f,
                        titleX + Math.min(colW * 0.92f, paint.measureText(title) + 170 * d),
                        h * 0.370f), 240);
            else
                brush(cv, titleX, h * 0.356f,
                        Math.min(colW * 0.98f, paint.measureText(title) + 150 * d),
                        h * 0.014f, col, 0.9f);
            paint.setShadowLayer(0, 0, 0, 0);
            /* Baris setting: plate sakura kecil, label kiri, nilai kanan. */
            float top = h * 0.384f, bottom = h * 0.820f;
            float rowH = h * 0.080f, gap = h * 0.011f;
            float contentH = panel.rows.size() * (rowH + gap) - gap;
            panelMaxScroll = Math.max(0f, contentH - (bottom - top));
            panelScroll = Math.max(0f, Math.min(panelMaxScroll, panelScroll));
            panelRowRects.clear();
            cv.save();
            cv.clipRect(x0 - 6 * d, top - 6 * d, x0 + colW + 6 * d, bottom + 6 * d);
            float y = top - panelScroll;
            for (int i = 0; i < panel.rows.size(); i++) {
                PanelRow row = panel.rows.get(i);
                RectF r = new RectF(x0, y, x0 + colW, y + rowH);
                panelRowRects.add(new RectF(r));
                boolean focused = i == panelFocus;
                int plateAlpha = focused || pressedPanelRow == i ? 255 : 228;
                paint.setStyle(Paint.Style.FILL);
                paint.setShader(null);
                paint.setColor(Color.argb(60, 0, 0, 0));
                cv.drawRoundRect(new RectF(r.left, r.top + 4 * d, r.right, r.bottom + 4 * d),
                        12 * d, 12 * d, paint);
                if (plateSmall != null) drawPlate(cv, plateSmall, r, plateAlpha, 190, 200);
                else drawPlateFallback(cv, r, plateAlpha / 255f);
                if (pressedPanelRow == i) {
                    paint.setColor(Color.argb(34, 255, 244, 214));
                    cv.drawRoundRect(r, 12 * d, 12 * d, paint);
                }
                if (focused) {
                    paint.setStyle(Paint.Style.STROKE);
                    paint.setStrokeWidth(Math.max(1f, 1.6f * d));
                    paint.setColor(Color.argb(235, 240, 210, 122));
                    cv.drawRoundRect(new RectF(r.left + 1.5f * d, r.top + 1.5f * d,
                            r.right - 1.5f * d, r.bottom - 1.5f * d), 12 * d, 12 * d, paint);
                    paint.setStyle(Paint.Style.FILL);
                }
                paint.setShadowLayer(4 * d, 0, 1.5f * d, Color.argb(165, 0, 0, 0));
                String value = row.value == null ? "" : row.value;
                if (row.action != null && !value.isEmpty()) value = value + "  ›";
                else if (row.action != null) value = "›";
                /* v80: label/value membungkus maks 2 baris, tidak langsung
                 * terpotong ellipsis; tinggi row/scroll tidak berubah. */
                paint.setTypeface(Typeface.DEFAULT);
                paint.setTextSize(h * 0.020f);
                java.util.List<String> vLines = value.isEmpty() ? java.util.Collections.emptyList()
                        : wrap(value, colW * 0.40f, 2);
                float valueW = 0;
                for (String vl : vLines) valueW = Math.max(valueW, paint.measureText(vl));
                if (!vLines.isEmpty()) valueW += rowH * 1.38f;
                paint.setColor(focused ? GOLD : Color.argb(225, 255, 255, 255));
                float vTop = r.centerY() - (vLines.size() - 1) * h * 0.013f + h * 0.0075f;
                for (int li = 0; li < vLines.size(); li++)
                    cv.drawText(vLines.get(li),
                            r.right - rowH * 1.25f - paint.measureText(vLines.get(li)),
                            vTop + li * h * 0.026f, paint);
                paint.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
                paint.setTextSize(h * 0.023f);
                paint.setColor(Color.argb(row.action == null ? 215 : 255, 255, 255, 255));
                java.util.List<String> lLines = wrap(row.label, colW - valueW - rowH * 1.15f, 2);
                float lTop = r.centerY() - (lLines.size() - 1) * h * 0.014f + h * 0.0085f;
                for (int li = 0; li < lLines.size(); li++)
                    cv.drawText(lLines.get(li), r.left + rowH * 1.08f, lTop + li * h * 0.028f, paint);
                paint.setShadowLayer(0, 0, 0, 0);
                y += rowH + gap;
            }
            cv.restore();
            if (panelMaxScroll > 0) {
                /* Indikator scroll tipis di kanan kolom. */
                float trackH = bottom - top;
                float thumbH = Math.max(28 * d, trackH * trackH / contentH);
                float thumbY = top + (trackH - thumbH) * (panelScroll / panelMaxScroll);
                paint.setColor(Color.argb(70, 255, 255, 255));
                cv.drawRoundRect(new RectF(x0 + colW + 10 * d, top, x0 + colW + 13 * d, bottom),
                        2 * d, 2 * d, paint);
                paint.setColor(Color.argb(210, 212, 175, 55));
                cv.drawRoundRect(new RectF(x0 + colW + 10 * d, thumbY, x0 + colW + 13 * d, thumbY + thumbH),
                        2 * d, 2 * d, paint);
            }
            /* Deskripsi panel (maks 3 baris) + footer bar yang sama
             * dengan menu utama. */
            drawFooter(cv, w, h, panel.desc,
                    busy ? t("TUNGGU…", "WAIT…")
                            : t("KETUK UNTUK PILIH     GESER UNTUK SCROLL     BACK UNTUK KEMBALI",
                                "TAP TO CHOOSE     SWIPE TO SCROLL     BACK TO RETURN"));
        }

        private void activate(int i) {
            if (busy) return;
            switch (i) {
                case 0: play(false); break;
                case 1: showGraphicsSettings(); break;
                case 2: showPerformanceSettings(); break;
                case 3: showDisplaySettings(); break;
                case 4: showModsSettings(); break;
                case 5: showControlsInfo(); break;
                case 6: showLanguageSettings(); break;
                case 7: showGpuSettings(); break;
                default: showSystemSettings(); break;
            }
        }

        private void activatePanelRow(int i) {
            if (busy || panel == null || i < 0 || i >= panel.rows.size()) return;
            panelFocus = i;
            Runnable action = panel.rows.get(i).action;
            invalidate();
            if (action != null) action.run();
        }

        private void snapTo(float target) {
            final float clamped = Math.max(0, Math.min(titleCount - 1, target));
            final float from = offset;
            final long start = System.currentTimeMillis();
            postOnAnimation(new Runnable() {
                @Override public void run() {
                    float t = Math.min(1f, (System.currentTimeMillis() - start) / 220f);
                    float e = 1f - (1f - t) * (1f - t);
                    offset = from + (clamped - from) * e;
                    invalidate();
                    if (t < 1f) postOnAnimation(this);
                }
            });
        }

        private void snap() {
            snapTo(Math.round(offset + velocity * 0.12f));
        }

        @Override public boolean onKeyDown(int keyCode, android.view.KeyEvent event) {
            if (panel != null) {
                if (keyCode == android.view.KeyEvent.KEYCODE_DPAD_DOWN
                        || keyCode == android.view.KeyEvent.KEYCODE_DPAD_UP) {
                    int next = panelFocus + (keyCode == android.view.KeyEvent.KEYCODE_DPAD_DOWN ? 1 : -1);
                    panelFocus = Math.max(0, Math.min(panel.rows.size() - 1, next));
                    float h = getHeight();
                    float top = h * 0.384f, rowH = h * 0.080f, gap = h * 0.011f, bottom = h * 0.820f;
                    float rowTop = top + panelFocus * (rowH + gap);
                    if (rowTop - panelScroll < top) panelScroll = rowTop - top;
                    if (rowTop + rowH - panelScroll > bottom) panelScroll = rowTop + rowH - bottom;
                    invalidate();
                    return true;
                }
                if (keyCode == android.view.KeyEvent.KEYCODE_DPAD_CENTER
                        || keyCode == android.view.KeyEvent.KEYCODE_ENTER
                        || keyCode == android.view.KeyEvent.KEYCODE_BUTTON_A) {
                    activatePanelRow(panelFocus);
                    return true;
                }
                if (keyCode == android.view.KeyEvent.KEYCODE_BACK
                        || keyCode == android.view.KeyEvent.KEYCODE_BUTTON_B) {
                    closePanel();
                    return true;
                }
                return super.onKeyDown(keyCode, event);
            }
            if (keyCode == android.view.KeyEvent.KEYCODE_DPAD_DOWN
                    || keyCode == android.view.KeyEvent.KEYCODE_DPAD_UP) {
                int next = Math.round(offset)
                        + (keyCode == android.view.KeyEvent.KEYCODE_DPAD_DOWN ? 1 : -1);
                velocity = 0;
                snapTo(next);
                return true;
            }
            if (keyCode == android.view.KeyEvent.KEYCODE_DPAD_CENTER
                    || keyCode == android.view.KeyEvent.KEYCODE_ENTER
                    || keyCode == android.view.KeyEvent.KEYCODE_BUTTON_A) {
                activate(Math.round(offset));
                return true;
            }
            return super.onKeyDown(keyCode, event);
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            float h = getHeight();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    downY = lastY = e.getY(); downX = e.getX();
                    lastTime = e.getEventTime(); dragging = true; moved = false; velocity = 0;
                    pressedRow = -1; pressedPanelRow = -1;
                    if (panel != null) {
                        for (int i = 0; i < panelRowRects.size(); i++)
                            if (panelRowRects.get(i).contains(e.getX(), e.getY())) pressedPanelRow = i;
                    } else {
                        for (int i = 0; i < rowRects.length; i++)
                            if (rowRects[i].contains(e.getX(), e.getY())) pressedRow = i;
                    }
                    invalidate();
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (!dragging) return true;
                    float dy = e.getY() - lastY;
                    if (Math.abs(e.getY() - downY) > touchSlop
                            || Math.abs(e.getX() - downX) > touchSlop) moved = true;
                    if (moved) {
                        if (panel != null) {
                            panelScroll = Math.max(0f, Math.min(panelMaxScroll, panelScroll - dy));
                        } else {
                            float step = h * 0.570f / 10.25f;   /* v197: 9 plate, total bobot 9 + 1,25 fokus */
                            /* Arah natural: geser ke bawah memilih menu berikutnya,
                             * geser ke atas kembali ke menu sebelumnya (pilihan
                             * mengikuti arah jari, tidak kebalik). */
                            offset += dy / step;
                            offset = Math.max(-0.4f, Math.min(titleCount - 0.6f, offset));
                            long now = e.getEventTime();
                            if (now > lastTime) velocity = (dy / step) * 1000f / (now - lastTime);
                            lastTime = now;
                        }
                        lastY = e.getY();
                        invalidate();
                    }
                    return true;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL: {
                    dragging = false;
                    int pressed = pressedRow, pressedPanel = pressedPanelRow;
                    pressedRow = -1; pressedPanelRow = -1;
                    if (!moved && e.getActionMasked() == MotionEvent.ACTION_UP) {
                        if (panel != null) {
                            if (backRect.contains(e.getX(), e.getY())) closePanel();
                            else if (pressedPanel >= 0
                                    && pressedPanel < panelRowRects.size()
                                    && panelRowRects.get(pressedPanel).contains(e.getX(), e.getY()))
                                activatePanelRow(pressedPanel);
                            else invalidate();
                        } else if (pressed >= 0 && rowRects[pressed].contains(e.getX(), e.getY())) {
                            if (pressed == Math.round(offset)) activate(pressed);
                            else { velocity = 0; snapTo(pressed); }
                        } else invalidate();
                    } else {
                        if (panel == null) snap();
                        else invalidate();
                    }
                    return true;
                }
                default: return super.onTouchEvent(e);
            }
        }
    }


    /* the zip's current entry as a stream whose close() leaves the zip open */
    private static final class NonClosing extends java.io.FilterInputStream {
        NonClosing(InputStream in) { super(in); }
        @Override public void close() { }
    }
}
