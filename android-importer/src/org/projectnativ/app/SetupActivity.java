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
    /* Urutan menu launcher v185 (Nelliel 2026-12-20 16:26): MAIN,
     * lalu GRAFIK..SISTEM. Shortcut FREE BATTLE di tampilan awal
     * DIHAPUS; Free Battle cukup dari Nirkabel di dalam game, jadi
     * skip logo/preload/cover shortcut tidak dipakai lagi. */
    private String menuTitle(int i) {
        switch (i) {
            case 0: return t("MAIN", "PLAY");
            case 1: return t("GRAFIK", "GRAPHICS");
            case 2: return t("PERFORMA", "PERFORMANCE");
            case 3: return t("TAMPILAN", "DISPLAY");
            case 4: return t("KONTROL", "CONTROLS");
            case 5: return t("BAHASA", "LANGUAGE");
            case 6: return "DRIVER";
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
            "hud_layout", "present_mode",   /* v110: 4 Smart Enhance sliders visible again */
            "hud_scale_w", "hud_scale_h", "hud_opacity", "hud_background", "hud_bg_opacity", "hud_x", "hud_y",
            "osb_layout_preset", "osb_edit", "pad_device", "shoulder_buttons", "touch_cursor_speed",
            "gyro", "gyro_pose", "gyro_sens", "camera", "camera_device", "controller_layout"));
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
        bg.setCornerRadius(999 * density);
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
        h.setTextColor(GOLD);
        h.setPadding(Math.round(4 * density), Math.round(12 * density), 0, Math.round(4 * density));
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
        settingsStore.migrateTextureBudgetV156(this);   /* v156 baseline texture 512 (Lowest tetap 256) */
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
            rows.add(new PanelRow("Render", renderLabel()
                    + (forcing ? t(" (ditimpa preset)", " (overridden by preset)") : ""),
                    this::showRenderSettings));
            rows.add(new PanelRow(t("Efek", "Effects"), effectsLabel()
                    + (forcing ? t(" (ditimpa preset)", " (overridden by preset)") : ""),
                    this::showEffectsSettings));
            rows.add(new PanelRow(t("Bayangan", "Shadow"), shadowLabel()
                    + (forcing ? t(" (ditimpa preset)", " (overridden by preset)") : ""),
                    this::showShadowSettings));
            rows.add(new PanelRow(t("Render 3D", "3D render"), sub3dLabel()
                    + (forcing ? t(" (ditimpa preset)", " (overridden by preset)") : ""),
                    this::showSub3dSettings));
            rows.add(new PanelRow(t("Semua setting Display", "All Display settings"), t("Smart Enhance dll.", "Smart Enhance etc."),
                    () -> showTabSettings("Display")));
            return new Panel("02", menuTitle(1),
                    t("Render, efek, dan bayangan. Preset ada di PERFORMA; Maksimal/Vita3K-like menimpa Render, Efek, dan Bayangan; "
                            + "Lowest hanya menulis default sekali lalu tiap item bisa diubah satu-satu. "
                            + "Perubahan berlaku mulai Main berikutnya.",
                      "Render, effects, and shadow. The preset lives in PERFORMANCE; Maximum/Vita3K-like override Render, Effects, and Shadow; "
                            + "Lowest only writes defaults once, then each item is individually adjustable. "
                            + "Changes apply from the next Play."), 2, rows);
        });
    }

    private void showPerformanceSettings() {
        if (busy) return;
        menu.openPanel(() -> {
            java.util.List<PanelRow> rows = new ArrayList<>();
            rows.add(new PanelRow("Preset", presetLabel(), this::showPresetSettings));
            rows.add(new PanelRow(t("HUD performa", "Performance HUD"), hudLabel(), this::showHudSettings));
            rows.add(new PanelRow(t("Semua setting Performance", "All Performance settings"), t("Sama seperti dalam game", "Same as in game"),
                    () -> showTabSettings("Performance")));
            return new Panel("03", menuTitle(2),
                    t("Preset performa dan HUD. Pilihan HUD di dalam game tetap menang "
                            + "atas default launcher.",
                      "Performance preset and HUD. The in-game HUD choice still wins "
                            + "over the launcher default."), 3, rows);
        });
    }

    private void showDisplaySettings() {
        if (busy) return;
        menu.openPanel(() -> {
            java.util.List<PanelRow> rows = new ArrayList<>();
            rows.add(new PanelRow(t("Layar", "Screen"), aspectLabel(), this::showAspectSettings));
            rows.add(new PanelRow("Smart Enhance + Display", t("Sama seperti dalam game", "Same as in game"),
                    () -> showTabSettings("Display")));
            rows.add(new PanelRow(t("Setting Game", "Game settings"), t("Frame rate, bahasa, volume", "Frame rate, language, volume"),
                    () -> showTabSettings("Game")));
            rows.add(new PanelRow("Cheat", cheatsLabel(), this::showCheatsSettings));
            rows.add(new PanelRow("MODS", modsLabel(), this::showModsSettings));   /* v117: tepat sesudah Cheat */
            /* v185: FREE BATTLE launcher dihapus, cukup Nirkabel in-game */
            return new Panel("04", menuTitle(3),
                    t("Rasio layar (Asli 16:9 atau Fullscreen Hor+) dan Smart Enhance "
                            + "filter layar.",
                      "Screen ratio (Original 16:9 or Fullscreen Hor+) and the Smart Enhance "
                            + "screen filter."), 4, rows);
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
                + "Kamera: geser di mana pun yang bebas di layar penuh (tombol dan joystick kiri tetap prioritas; setting Area kamera). Ketukan singkat di layar = sentuhan "
                + "layar Vita untuk menu. Select/Start di bawah tengah, tombol menu di antara "
                + "keduanya.\n\n"
                + "Daftar ini bisa dibuka lagi kapan saja di KONTROL -> Tombol Mobile.",
                "Mobile mode (on-screen button = Vita button):\n\n"
                + "Attack = Square\nHeavy = Triangle\nDash = Circle\nJump = X (Cross)\n"
                + "Skill 1 = L+Square\nSkill 2 = L+Triangle\nSecret = L+Circle\n"
                + "Tenshin = L\nAerial = R, then Circle (macro delay)\nFrantic = R, then Triangle (macro delay)\nBlock = R\n"
                + "Lock = D-pad up\nLimit = D-pad down\nD-pad = Vita directions\n\n"
                + "Floating left joystick: touch and drag on the left to move. "
                + "Camera: swipe anywhere free on the full screen (buttons and the left joystick keep priority; Camera area setting). A short tap is a Vita touchscreen "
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
                + "Secret = L+Circle, Tenshin = L, Aerial = R lalu Circle, Frantic = R lalu Triangle (jeda langkahnya setting Delay langkah macro, bawaan 0,3 dtk).",
                "\n\nMacros: one button presses several Vita buttons at once. "
                + "Built-in macros: Skill 1 = L+Square, Skill 2 = L+Triangle, "
                + "Secret = L+Circle, Tenshin = L, Aerial = R then Circle, Frantic = R then Triangle (step gap is the Macro step delay setting, default 0.3 s)."));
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
                + "Semua setting Controls -> Macro kustom (maksimal 8 per mode): "
                + "pilih kombinasi tombol Vita yang ditekan bersamaan, lalu atur "
                + "label, posisi, dan ukurannya.",
                "\nNo custom macros yet. Create/edit them in CONTROLS -> "
                + "All Controls settings -> Custom macros (up to 8 per mode): "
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
            rows.add(new PanelRow(t("Macro kustom", "Custom macros"), macroSummaryLabel(),
                    () -> showTabSettings("Controls")));
            rows.add(new PanelRow(t("Semua setting Controls", "All Controls settings"),
                    t("Sama seperti dalam game", "Same as in game"),
                    () -> showTabSettings("Controls")));
            return new Panel("05", menuTitle(4),
                    t("Mode Emulator / Macro / Mobile, macro kustom, Vita touchscreen, "
                            + "dan reset posisi/ukuran tombol.",
                      "Emulator / Macro / Mobile modes, custom macros, Vita touchscreen, "
                            + "and button position/size reset."), 5, rows);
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
            rows.add(new PanelRow(t("Bahasa UI launcher: Indonesia",
                            "Launcher UI language: Indonesia"),
                    !uiEnglish() ? t("Aktif sekarang", "Active now") : t("Pilih", "Select"),
                    () -> setUiLanguage(false)));
            rows.add(new PanelRow(t("Bahasa UI launcher: English",
                            "Launcher UI language: English"),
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
            return new Panel("06", menuTitle(5),
                    t("UI launcher dan teks game terpisah. ", "Launcher UI and game text are separate. ")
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
            case "render_scale": return t("Skala render", "Render scale");
            case "render_scale_mode": return t("Mode render", "Render mode");
            case "effect_scale": return t("Skala layer efek", "Effect-layer scale");
            case "lean_present": return t("Present ringan (lewati CAS)", "Lean present (skip CAS)");
            case "post_fast": return t("Post cepat (CAS di resolusi render)", "Fast post (CAS at render res)");
            case "mapped_cache": return t("Cache mapped eksperimental", "Experimental mapped cache");
            case "present_pacing": return t("Pacing present anti-flicker", "Anti-flicker present pacing");
            case "framegen": return t("Frame generation", "Frame generation");
            case "aspect": return t("Penyesuaian gambar", "Picture fit");
            case "aspect_ratio": return t("Widescreen Hor+ (rasio layar)", "Widescreen Hor+ (screen ratio)");
            case "hud_layout": return t("Layout HUD game (tersimpan)", "Game HUD layout (saved)");
            case "present_mode": return t("Mode presentasi frame", "Frame presentation mode");
            case "post_aa": return t("Anti-aliasing", "Anti-aliasing");
            case "sharpen": return t("Penajaman gambar (sharpen)", "Image sharpening");
            case "smart_enhance": return t("Smart Enhance", "Smart Enhance");
            case "smart_mode": return t("Mode Smart Enhance", "Smart Enhance mode");
            case "smart_sat": return t("Saturasi %", "Saturation %");
            case "smart_sharp": return t("Ketajaman %", "Sharpness %");
            case "smart_contrast": return t("Kontras %", "Contrast %");
            case "smart_bright": return t("Kecerahan %", "Brightness %");
            case "anisotropy": return t("Filter tekstur miring (anisotropic)", "Texture filtering (anisotropic)");
            case "effects_mode": return t("Efek", "Effects");
            case "shadow_mode": return t("Bayangan", "Shadow");
            case "sub3d_scale": return t("Render 3D", "3D render scale");
            case "shadow_filter": return t("Tepi bayangan", "Shadow edges");
            case "texture_budget_mb": return t("Anggaran cache tekstur", "Texture cache budget");
            case "thread_mode": return t("Penempatan thread", "Thread placement");
            case "frame_rate": return t("Frame rate / Native 45/60", "Frame rate / Native 45/60");
            case "game_lang": return t("Bahasa game (sistem Vita)", "Game language (Vita system)");
            case "volume": return t("Volume", "Volume");
            case "audio_backend": return t("Backend audio", "Audio backend");
            case "audio_latency": return t("Latensi audio", "Audio latency");
            case "controller_layout": return t("Layout controller", "Controller layout");
            case "osb": return t("Tombol layar", "On-screen buttons");
            case "osb_size": return t("Ukuran tombol", "Button size");
            case "osb_alpha": return t("Kepekatan tombol layar (opacity)", "On-screen button opacity");
            case "osb_layout_preset": return t("Preset layout (Emulator)", "Layout preset (Emulator)");
            case "osb_touch_mode": return t("Mode kontrol sentuh", "Touch control mode");
            case "osb_mobile_dpad": return t("D-pad mode Mobile", "Mobile mode D-pad");
            case "osb_edit": return t("Edit layout", "Edit layout");
            case "vita_touch": return t("Vita touchscreen", "Vita touchscreen");
            case "osb_vibrate": return t("Getaran tombol", "Button vibration");
            case "stick_l_sens": return t("Sensitivitas analog kiri", "Left stick sensitivity");
            case "stick_l_dead": return t("Deadzone analog kiri", "Left stick deadzone");
            case "stick_r_sens": return t("Sensitivitas analog kanan", "Right stick sensitivity");
            case "camera_sens": return t("Sensitivitas kamera", "Camera sensitivity");
            case "camera_area": return t("Area kamera", "Camera area");
            case "analog_follow": return t("Ikut analog (batas pindah)", "Analog base follow");
            case "macro_step_delay_ms": return t("Delay langkah macro (Frantic/Aerial)", "Macro step delay (Frantic/Aerial)");
            case "shader_prep": return t("Shader prewarm (siapkan di awal)", "Shader prewarm");
            case "stick_r_dead": return t("Deadzone analog kanan", "Right stick deadzone");
            case "pad_device": return t("Gamepad (kosong = otomatis)", "Gamepad (empty = automatic)");
            case "shoulder_buttons": return t("Tombol bahu", "Shoulder buttons");
            case "touch_cursor_speed": return t("Kecepatan kursor sentuh", "Touch cursor speed");
            case "gyro": return t("Gyro", "Gyro");
            case "gyro_pose": return t("Pose gyro", "Gyro pose");
            case "gyro_sens": return t("Sensitivitas gyro", "Gyro sensitivity");
            case "camera": return t("Kamera", "Camera");
            case "camera_device": return t("Device kamera", "Camera device");
            case "hud_display": return t("HUD performa", "Performance HUD");
            case "hud_cpu": return t("HUD: CPU", "HUD: CPU");
            case "hud_gpu": return t("HUD: GPU", "HUD: GPU");
            case "hud_power": return t("HUD: Power", "HUD: Power");
            case "hud_fps": return t("HUD: FPS", "HUD: FPS");
            case "hud_graph": return t("HUD: grafik", "HUD: graph");
            case "hud_ram": return t("HUD: RAM", "HUD: RAM");
            case "hud_tmp": return t("HUD: suhu", "HUD: temperature");
            case "hud_perf_layout": return t("Layout HUD performa", "Performance HUD layout");
            case "hud_x": return t("Posisi HUD X", "HUD position X");
            case "hud_y": return t("Posisi HUD Y", "HUD position Y");
            case "hud_scale_w": return t("Panjang HUD performa (horizontal \u00d7)", "Performance HUD length (horizontal \u00d7)");
            case "hud_scale_h": return t("Lebar HUD performa (vertikal \u00d7)", "Performance HUD width (vertical \u00d7)");
            case "hud_opacity": return t("Opacity teks/grafik HUD", "HUD text/graph opacity");
            case "hud_background": return t("Background hitam HUD", "HUD black background");
            case "hud_bg_opacity": return t("Opacity background HUD", "HUD background opacity");
            case "perf_log": return t("Log performa (CSV)", "Performance log (CSV)");
            case "diag_hitch": return t("Diagnostik hitch (log frame lambat)", "Hitch diagnostics (slow-frame log)");
            case "cheat_hp": return t("Cheat: HP tak terbatas", "Cheat: Infinite HP");
            case "cheat_sp": return t("Cheat: SP tak terbatas (ninja gauge)", "Cheat: Infinite SP (ninja gauge)");
            case "cheat_zeni": return t("Cheat: Zeni maksimum", "Cheat: Max zeni");
            case "menu_lang": return t("Bahasa menu setting dalam game", "In-game settings menu language");
            default: return key;
        }
    }

    /* v80: penjelasan singkat tiap setting launcher (ID/EN), tampil di
     * bawah label di dialog tab. Key/default/range tidak berubah. */
    private String settingHelp(String key) {
        switch (key) {
            case "render_scale": return t("Kelipatan resolusi gambar dari 960x544. Lebih tinggi lebih tajam, lebih berat.", "Picture resolution multiple of 960x544. Higher is sharper and heavier.");
            case "render_scale_mode": return t("Penuh: semua di skala render. Pintar: 3D di skala render, efek/2D di skala layer efek. Pintar hanya bekerja di render di atas 1x; di 1x efek battle ditangani Efek Dikurangi + layer 3D sub-1x.", "Full: everything at render scale. Smart: 3D at render scale, effects/2D at the effect-layer scale. Smart only engages above render 1x; at 1x battle effects use Effects Reduced + sub-1x 3D layer.");
            case "effect_scale": return t("Efek transparan besar/2D dirender di skala ini. 0,5x = pilihan Lowest: fill jauh ringan, efek lebih lembut.", "Large transparent effects/2D render at this scale. 0.5x = the Lowest choice: much less fill, softer effects.");
            case "lean_present": return t("Lewati pass penajaman/Smart Enhance fullscreen; FXAA mengikuti setting Anti-aliasing. Nilai tersimpan tidak dihapus.", "Skip the full-screen sharpening/Smart Enhance pass; FXAA follows the Anti-aliasing setting. Saved values are kept.");
            case "post_fast": return t("Penajaman/Smart Enhance di resolusi render lalu upscale: GPU lebih ringan, gambar sedikit lebih lembut. Mati = kualitas penuh seperti biasa.", "Sharpening/Smart Enhance at render resolution, then upscale: lighter GPU, slightly softer picture. Off = full quality as before.");
            case "mapped_cache": return t("Index buffer dan bundle vertex berulang dipakai ulang dari buffer GPU persisten (validasi generation). Gambar sama. Default nyala di perangkat 4+ inti besar (bukti T820: ritme present jauh stabil), mati di perangkat 2 inti besar; pilihan tersimpanmu selalu menang. Mati = jalur lama.", "Index buffers and repeated vertex bundles are reused from persistent GPU buffers (generation validation). Same picture. Default on for 4+ big-core devices (T820 evidence: present rhythm far steadier), off on 2-big-core devices; your saved choice always wins. Off = old path.");
            case "present_pacing": return t("Cegah mailbox membuang frame saat GPU penuh (flicker). Frame terbaru tetap tampil; matikan hanya untuk membandingkan.", "Stops mailbox dropping frames when the GPU is saturated (flicker). Latest frame still shows; turn off only to compare.");
            case "framegen": return t("Campur frame buatan di antara frame asli: 1,5x = 30 ke 45, 2x = 30 ke 60 / Native 45 ke 90 / Native 60 ke 120 yang disubmit. Panel membatasi yang ditampilkan (90/120 di panel 60 Hz tetap maks 60). Menambah latency/ghosting, berhenti saat movie. Di 2x menambah beban GPU.", "Blend generated frames between real ones: 1.5x = 30 to 45, 2x = 30 to 60 / Native 45 to 90 / Native 60 to 120 submitted. The panel caps display (90/120 on a 60 Hz panel still shows at most 60). Adds latency/ghosting, suspended in movies. Adds GPU load at 2x.");
            case "aspect": return t("Pas: gambar utuh. Regang: penuh tapi bentuk berubah. Isi: penuh, tepi terpotong. Movie selalu Pas 16:9.", "Fit: whole picture. Stretch: full, shape changes. Fill: full, edges cropped. Movies always Fit 16:9.");
            case "aspect_ratio": return t("Hor+: pandangan melebar ke samping, semuanya ikut (menu/HUD juga), movie tetap 16:9.", "Hor+: view widens sideways, everything follows (menus/HUD too), movies stay 16:9.");
            case "hud_layout": return t("Pilihan tersimpan saja: saat Hor+ nyala HUD ikut melebar, ini tidak mempersempit apa pun.", "Saved choice only: with Hor+ on the HUD widens too; this narrows nothing.");
            case "present_mode": return t("Cara frame ke layar. Mailbox: lag kecil. Vsync: tanpa tearing. Berlaku setelah restart game.", "How frames reach the screen. Mailbox: low lag. Vsync: no tearing. Applies after game restart.");
            case "post_aa": return t("Menghaluskan tepi bergerigi. FXAA Cepat paling ringan.", "Smooths jagged edges. FXAA Fast is the lightest.");
            case "sharpen": return t("Penajaman gambar akhir. Mati = 0. Saat Present ringan nyala, nilai ini dilewati (tidak dihapus).", "Final image sharpening. Off = 0. While Lean present is on this is bypassed (not erased).");
            case "smart_enhance": return t("Filter warna/ketajaman layar. Saat Present ringan nyala, filter ini dilewati (tidak dihapus).", "Screen colour/sharpness filter. While Lean present is on it is bypassed (not erased).");
            case "smart_mode": return t("Preset empat slider Smart Enhance; geser slider jadi Kustom.", "Preset for the four Smart Enhance sliders; moving one makes it Custom.");
            case "smart_sat": case "smart_sharp": case "smart_contrast": case "smart_bright":
                return t("Slider Smart Enhance; 100% = tidak berubah.", "Smart Enhance slider; 100% = unchanged.");
            case "anisotropy": return t("Tekstur tetap tajam saat dilihat miring. Nilai sah 1/2/4/8/16.", "Textures stay sharp at an angle. Valid values 1/2/4/8/16.");
            case "effects_mode": return t("Penuh: semua efek. Dikurangi: separuh draw efek transparan dites-kedalaman dibuang (pilihan Lowest); layer 0,5x hanya quad 2D/HUD bila menguntungkan, terutama render di atas 1x. Mati: draw efek transparan yang dites kedalaman dilewati; karakter, dunia, UI dan dialog tetap. Berlaku langsung di dalam game, mulai Main berikutnya dari launcher.", "Full: all effects. Reduced: half the depth-tested transparent effect draws are dropped (the Lowest choice); the 0.5x layer only takes 2D/HUD quads when profitable, mainly above render 1x. Off: transparent depth-tested effect draws are skipped; characters, world, UI and dialogue stay. Applies at once in game, from the next Play from the launcher.");
            case "shadow_mode": return t("Asli: bayangan original. Setengah: bayangan diperbarui tiap dua frame (lebih ringan, telat satu frame). Mati: tanpa bayangan dan pass bayangan dilewati (paling ringan; pilihan Lowest). Berlaku langsung di dalam game, mulai Main berikutnya dari launcher.", "Native: the original shadow. Half: shadows update every second frame (lighter, one frame late). Off: no shadows and the shadow pass is skipped (lightest; the Lowest choice). Applies at once in game, from the next Play from the launcher.");
            case "sub3d_scale": return t("Prototipe GPU lemah: dunia 3D dirender 0,75x (720x408, pilihan Lowest) atau 0,5x (480x272) lalu di-upscale; UI, HUD dan tulisan tetap 1x. Hanya di render scale 1x; movie, menu dan scene ringan tidak disentuh, Maksimal memaksanya mati. Berlaku langsung di dalam game, mulai Main berikutnya dari launcher.", "Weak-GPU prototype: the 3D world renders at 0.75x (720x408, the Lowest choice) or 0.5x (480x272) and is upscaled; UI, HUD and text stay 1x. Only at render scale 1x; movies, menus and light scenes are untouched, Maximum forces it off. Applies at once in game, from the next Play from the launcher.");
            case "shadow_filter": return t("Kelembutan tepi bayangan. Asli Vita = seperti aslinya.", "Shadow edge softness. Original Vita = as the original.");
            case "texture_budget_mb": return t("Cache tekstur GPU. Default 512 MB (v156 baseline), Lowest 256 MB; terlalu kecil bisa reload tekstur/nyendat, terlalu besar RAM naik.", "GPU texture cache. Default 512 MB (v156 baseline), Lowest 256 MB; too low can reload textures/hitch, too high raises RAM.");
            case "thread_mode": return t("Normal paling cepat. 2 inti besar lebih stabil tapi lebih lambat. Normal+audio stabil melindungi thread audio CRI. Dinamis penuh (termasuk tepat 2 inti besar): thread movable tersibuk dipindah ke inti besar, thread ringan diusir ke inti kecil, audio CRI/Cubeb prioritas -16 best-effort, aq/render/window tidak pernah diusir dan CRI tidak mengambil inti aq. Berlaku setelah restart.", "Normal is fastest. 2-big-core is steadier but slower. Normal+stable audio protects CRI audio threads. Full Dynamic (including exactly 2 big cores): the busiest movable thread moves to a big core, light threads are evicted to little cores, CRI/Cubeb audio gets best-effort -16 priority, aq/render/window are never evicted and CRI never takes the aq core. Applies after a restart.");
            case "analog_follow": return t("Seberapa jauh dasar analog melayang boleh pindah mengikuti jari. Tetap: diam di titik sentuh. Radius: mengikuti dalam radius terbatas. Bebas: mengikuti ke mana pun. Terpisah dari deadzone stick.", "How far the floating analog base may move after your finger. Fixed: stays where the thumb landed. Radius: follows within a limited radius. Free: follows anywhere. Separate from the stick deadzone.");
            case "macro_step_delay_ms": return t("Frantic menekan R dulu, lalu Triangle sesudah delay ini; Aerial menekan R dulu, lalu Circle. Bawaan 300 ms (0,3 dtk); 0 = bersamaan seperti dulu. Ketukan singkat tetap menyelesaikan dua langkah. Macro kustom tidak berubah.", "Frantic presses R first, then Triangle after this delay; Aerial presses R first, then Circle. Default 300 ms (0.3 s); 0 = both at once, as before. A short tap still completes both steps. Custom macros are unchanged.");
            case "shader_prep": return t("Shader/pipeline yang sudah dikenal disiapkan saat masuk dari cache persisten dengan progres; yang baru ditambah asinkron saat main dan dicatat untuk start berikutnya. Dibatasi di perangkat 4 GB. Berlaku setelah restart.", "Known shaders/pipelines are built at entry from the persistent cache with progress; new ones are added asynchronously and recorded for the next start. Capped on 4 GB devices. Applies after a restart.");
            case "frame_rate": return t("30 = asli stabil. Native 45 eksperimental: guest dipacing host ke 45 frame unik/detik (grid 22,2 ms; di panel 60 Hz pulldown 3:2). Native 60 eksperimental: guest sampai 60 frame unik/detik. Keduanya bukan framegen; framegen bisa digabung (45 ke 90, 60 ke 120). Movie/video mundur ke 30. Rekomendasi render 1x/1,5x, 2x mungkin tidak kuat 60. Cek kecepatan animasi/timer/audio saat main.", "30 = stable original. Native 45 experimental: guest host-paced to 45 unique frames/s (22.2 ms grid; 3:2 pulldown on a 60 Hz panel). Native 60 experimental: guest up to 60 unique frames/s. Neither is framegen; framegen can combine (45 to 90, 60 to 120). Movies/videos fall back to 30. Recommended at render 1x/1.5x; 2x may not hold 60. Check animation/timer/audio speed in play.");
            case "game_lang": return t("Bahasa sistem Vita yang dilihat game. Beda dari patch teks Indonesia dan bahasa menu.", "Vita system language the game sees. Separate from the Indonesian text patch and menu language.");
            case "volume": return t("Volume suara game.", "Game sound volume.");
            case "audio_backend": return t("Cubeb (ring callback, tanpa sambungan silence) atau SDL (fallback). Berlaku setelah restart.", "Cubeb (callback ring, no silence splices) or SDL (fallback). Applies after a restart.");
            case "audio_latency": return t("Cubeb saja. Rendah = paling responsif (bentuk v102). Seimbang = default. Stabil = bank audio lebih dalam untuk perangkat lemah, suara sedikit lebih telat. Berlaku setelah restart.", "Cubeb only. Low = most responsive (the v102 shape). Balanced = default. Stable = deeper audio bank for weak devices, sound slightly later. Applies after a restart.");
            case "controller_layout": return t("Cara aksi layar sentuh dilakukan; berlaku mulai Main berikutnya.", "How touch actions are done; applies from the next Play.");
            case "osb": return t("Tombol sentuh di layar: otomatis, selalu nyala, atau mati.", "On-screen touch buttons: automatic, always on, or off.");
            case "osb_size": return t("Ukuran semua tombol layar sekaligus.", "Size of all on-screen buttons together.");
            case "osb_alpha": return t("Kepekatan tombol layar; kecil = lebih transparan.", "Button opacity; lower = more transparent.");
            case "osb_layout_preset": return t("Preset posisi tombol mode Emulator.", "Button position preset for Emulator mode.");
            case "osb_touch_mode": return t("Mode kontrol sentuh: Emulator, Macro, atau Mobile.", "Touch control mode: Emulator, Macro, or Mobile.");
            case "osb_mobile_dpad": return t("D-pad khusus mode Mobile.", "D-pad for Mobile mode.");
            case "osb_edit": return t("Mode geser posisi/ukuran tombol sambil bermain.", "Drag button position/size while playing.");
            case "vita_touch": return t("Sentuh layar = sentuh Vita (untuk menu game).", "Screen touch acts as Vita touch (for game menus).");
            case "osb_vibrate": return t("Getar saat tombol layar ditekan.", "Vibrate when an on-screen button is pressed.");
            case "stick_l_sens": case "stick_r_sens": return t("Sensitivitas analog; besar = lebih cepat bergerak.", "Stick sensitivity; higher moves faster.");
            case "camera_sens": return t("Geser kamera saja (semua mode sentuh). 100% = bawaan; besar = kamera lebih cepat berputar.", "Camera swipe only (every touch mode). 100% = default; higher turns the camera faster.");
            case "camera_area": return t("Layar penuh (bawaan): geser di mana pun yang bebas untuk kamera, semua mode sentuh, bahkan saat tombol disembunyikan; tombol/menu dan joystick kiri Mobile tetap prioritas, ketukan singkat tetap sentuhan layar Vita. Sisi kanan saja: area kotak lama.", "Full screen (default): swipe anywhere free for camera, every touch mode, even with buttons hidden; buttons/menu and the Mobile left joystick keep priority, a short tap stays a Vita touchscreen tap. Right side only: the old boxed area.");
            case "stick_l_dead": case "stick_r_dead": return t("Zona mati radial analog (controller + sentuh) 0-50%; 0% = bawaan, gerakan kecil/drift diabaikan, defleksi penuh tetap maksimum.", "Radial stick deadzone (controller + touch) 0-50%; 0% = default, small movement/drift ignored, full deflection still reaches max.");
            case "pad_device": return t("Nama gamepad; kosong = otomatis.", "Gamepad name; empty = automatic.");
            case "shoulder_buttons": return t("Tombol bahu L/R dipetakan ke trigger atau bumper.", "Shoulder L/R mapped to triggers or bumpers.");
            case "touch_cursor_speed": return t("Kecepatan kursor sentuh.", "Touch cursor speed.");
            case "gyro": return t("Pakai gyro HP sebagai sensor gerak Vita.", "Use the phone gyro as the Vita motion sensor.");
            case "gyro_pose": return t("Posisi diam perangkat untuk gyro.", "Device resting pose for the gyro.");
            case "gyro_sens": return t("Sensitivitas gyro.", "Gyro sensitivity.");
            case "camera": return t("Kamera belakang game: lampu, kamera asli, atau gelap.", "Game rear camera: lamp, real camera, or dark.");
            case "camera_device": return t("Nama device kamera; kosong = otomatis.", "Camera device name; empty = automatic.");
            case "hud_display": return t("Panel statistik performa di atas game.", "Performance stats panel over the game.");
            case "hud_cpu": case "hud_gpu": case "hud_power": case "hud_fps":
            case "hud_graph": case "hud_ram": case "hud_tmp":
                return t("Baris statistik ini di HUD performa.", "This stat row in the performance HUD.");
            case "hud_perf_layout": return t("Panel HUD performa vertikal atau horizontal.", "Performance HUD panel vertical or horizontal.");
            case "hud_x": case "hud_y": return t("Posisi panel HUD performa di layar.", "Performance HUD panel position on screen.");
            case "hud_scale_w": case "hud_scale_h": return t("Ukuran panel HUD performa (50-200%).", "Performance HUD panel size (50-200%).");
            case "hud_opacity": return t("Kepekatan teks/grafik HUD saja (20-100%). Tombol sentuh tidak terpengaruh.", "HUD text/graph opacity only (20-100%). Touch buttons unaffected.");
            case "hud_background": return t("Panel hitam ringkas pas isi di belakang HUD. Mati = transparan seperti semula.", "Compact black panel tightly around the HUD. Off = transparent as before.");
            case "hud_bg_opacity": return t("Kepekatan panel hitam HUD saja (0-100%), terpisah dari teks/grafik.", "Black HUD panel opacity only (0-100%), separate from text/graph.");
            case "perf_log": return t("Tulis log performa CSV tiap detik untuk diagnosis.", "Write a per-second performance CSV log for diagnosis.");
            case "diag_hitch": return t("Catat penyebab frame di atas 25 ms (shader/pipeline/tekstur/ring/readback/IO) + thread menunggu apa, ikut Kirim log. Default mati; sesi diagnostik lebih berat dan FPS-nya tidak bisa dibandingkan A/B. Berlaku setelah restart game.", "Log what made frames over 25 ms (shader/pipeline/texture/ring/readback/IO) plus what threads wait on, included in Send log. Default off; a diagnostic session is heavier and its FPS is not A/B-comparable. Applies after a game restart.");
            case "menu_lang": return t("Bahasa menu setting dalam game saja; teks game terpisah di menu BAHASA.", "In-game settings menu language only; game text is separate in LANGUAGE.");
            case "cheat_hp": return t("HP kamu diisi penuh tiap frame selama masih hidup. Satu serangan yang langsung membunuh tetap bisa membunuh. Default mati; simpan salinan save dulu.", "Your HP is refilled to full every frame while alive. A single hit that kills outright can still kill. Default off; keep a copy of your saves first.");
            case "cheat_sp": return t("Scroll ninja gauge kamu tetap penuh, jadi Secret Ninja Art bisa dipakai berulang kali. Default mati.", "Your ninja gauge scrolls stay full, so Secret Ninja Arts can be used again and again. Default off.");
            case "cheat_zeni": return t("Zeni kamu ditahan di 9.999.999. Ditulis di memori saja; game sendiri yang menyimpannya. Default mati; simpan salinan save dulu.", "Your zeni is held at 9,999,999. Written in memory only; the game saves it itself. Default off; keep a copy of your saves first.");
            default: return "";
        }
    }

    /* Nama tab + nilai pilihan ditampilkan mengikuti bahasa UI; nilai
     * yang disimpan di settings.ini tidak berubah. */
    private String tabLabel(String tab) {
        switch (tab) {
            case "Display": return "Display";
            case "Game": return "Game";
            case "Controls": return t("Kontrol", "Controls");
            case "Performance": return t("Performa", "Performance");
            case "Help": return t("Bantuan", "Help");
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
            case "window": return t("Fullscreen Hor+", "Fullscreen Hor+");
            case "frame": return t("Bingkai tengah", "Centred frame");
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
            case "vsync": return "Vsync";
            case "mailbox": return "Mailbox";
            case "immediate": return "Immediate";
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
            if ("aspect_ratio".equals(def.key) && "stretch".equals(v))
                return t("Regang (penuh)", "Stretch (full)");
            if ("hud_layout".equals(def.key) && "stretch".equals(v))
                return t("Diregangkan", "Stretched");
            if ("game_lang".equals(def.key)) return choiceLabel(v) == v ? v : choiceLabel(v);
            return choiceLabel(v);
        }
        double d;
        try { d = Double.parseDouble(v); } catch (Exception e) { return v; }
        int i = (int) Math.round(d);
        switch (def.key) {
            case "render_scale_mode": return i == 0 ? t("Penuh", "Full") : t("Pintar", "Smart");
            case "post_aa": return i == 0 ? t("Mati", "Off") : i == 1 ? "FXAA" : t("FXAA Cepat", "FXAA Fast");
            case "smart_mode":
                return i == 0 ? t("Standar", "Standard") : i == 1 ? "Vivid"
                        : i == 2 ? t("Sinematik", "Cinematic") : t("Kustom", "Custom");
            case "effects_mode":
                return i == 0 ? t("Penuh", "Full") : i == 1 ? t("Dikurangi", "Reduced") : t("Mati", "Off");
            case "shadow_mode":
                return i == 0 ? t("Asli", "Native") : i == 1 ? t("Setengah", "Half") : t("Mati", "Off");
            case "sub3d_scale":
                return i == 0 ? t("1x (mati)", "1x (off)") : i == 1 ? t("3D 0,75x", "3D 0.75x") : t("3D 0,5x", "3D 0.5x");
            case "shadow_filter":
                return i == 0 ? t("Asli Vita", "Original Vita")
                        : i == 1 ? t("Lembut", "Soft") : t("Lebih lembut", "Softer");
            case "hud_perf_layout": return i == 0 ? t("Vertikal", "Vertical") : t("Horizontal", "Horizontal");
            case "controller_layout":
                return i == 0 ? t("Tanya dulu", "Ask first") : i == 1 ? t("Standar", "Standard") : "PS TV";
            case "audio_backend":
                return i == 0 ? "SDL" : "Cubeb";
            case "audio_latency":
                return i == 0 ? t("Rendah", "Low") : i == 1 ? t("Seimbang", "Balanced") : t("Stabil", "Stable");
            case "thread_mode":
                return i == 0 ? t("Normal", "Normal") : i == 1 ? t("2 inti besar", "2 big cores") : i == 2 ? t("Normal+audio stabil", "Normal+stable audio") : t("Dinamis", "Dynamic");
            case "texture_budget_mb": return i + " MB";
            case "frame_rate": return i >= 60 ? "Native 60 FPS" : i >= 45 ? "Native 45 FPS" : i + " FPS";
            case "framegen": { int base = settingsStore.getInt("frame_rate", 30);
                if (i == 150) return base == 30 ? "1,5\u00d7 (30\u219245)" : "1,5\u00d7 (" + t("tidak valid di Native ", "invalid at Native ") + base + ")";
                if (i == 200) return "2\u00d7 (" + base + "\u2192" + (base * 2) + ")";
                if (i == 1) return base == 30 ? "2\u00d7 (30\u219260, legacy)" : t("legacy (tidak aktif di Native ", "legacy (inactive at Native ") + base + ")";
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
            case "macro_step_delay_ms": return Math.round(d) + " ms";
            case "sharpen":
                return d <= 0 ? t("Mati", "Off") : numLabel(d, "");
            default:
                return def.type == SettingsStore.Type.INT
                        ? Integer.toString(i) : numLabel(d, "");
        }
    }

    private String settingValueLabel(SettingsStore.Def def) {
        return formatSettingValue(def, settingsStore.get(def.key));
    }

    /* Group headings per tab (shared renderer): every catalogue screen
     * gets the same grouped-card treatment, no rows removed. */
    private String settingGroup(String tab, String key) {
        switch (key) {
            case "render_scale": case "render_scale_mode": case "effect_scale": case "sub3d_scale":
            case "lean_present": case "post_fast": case "present_pacing":
                return t("Render", "Render");
            case "aspect": case "aspect_ratio": case "hud_layout": case "present_mode":
                return t("Layar", "Screen");
            case "post_aa": case "sharpen":
                return t("Gambar & filter", "Picture & filter");
            case "smart_enhance": case "smart_mode":
            case "smart_sat": case "smart_sharp": case "smart_contrast": case "smart_bright":
                return "Smart Enhance";
            case "anisotropy": case "shadow_filter": case "effects_mode": case "shadow_mode":
                return t("Tekstur & bayangan", "Textures & shadow");
            case "frame_rate": case "game_lang": case "volume": case "audio_backend": case "audio_latency": case "controller_layout":
                return t("Game", "Game");
            case "osb": case "osb_size": case "osb_alpha": case "osb_layout_preset":
            case "osb_touch_mode": case "osb_mobile_dpad": case "osb_edit":
            case "vita_touch": case "osb_vibrate": case "macro_step_delay_ms":
                return t("Tombol layar & sentuh", "On-screen buttons & touch");
            case "stick_l_sens": case "stick_l_dead": case "stick_r_sens": case "stick_r_dead":
            case "camera_sens": case "camera_area": case "analog_follow":
            case "pad_device": case "shoulder_buttons": case "touch_cursor_speed":
                return t("Analog & gamepad", "Sticks & gamepad");
            case "gyro": case "gyro_pose": case "gyro_sens": case "camera": case "camera_device":
                return t("Sensor & kamera", "Sensors & camera");
            case "hud_display": case "hud_cpu": case "hud_gpu": case "hud_power":
            case "hud_fps": case "hud_graph": case "hud_ram": case "hud_tmp":
                return t("HUD performa", "Performance HUD");
            case "hud_perf_layout": case "hud_x": case "hud_y": case "hud_scale_w": case "hud_scale_h":
                return t("Posisi & ukuran HUD", "HUD position & size");
            case "hud_opacity": case "hud_background": case "hud_bg_opacity":
                return t("Tampilan HUD", "HUD appearance");
            case "framegen": case "mapped_cache": case "thread_mode": case "texture_budget_mb": case "shader_prep":
                return t("Mesin", "Engine");
            case "perf_log": case "diag_hitch":
                return t("Diagnosis", "Diagnostics");
            case "menu_lang":
                return t("Bahasa menu", "Menu language");
            default:
                return tabLabel(tab);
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
                        + "Posisi/ukuran/opacity/label diatur sambil bermain (edit posisi). "
                        + "Frantic/Aerial bawaan berurutan (R dulu, lalu Triangle/Circle); "
                        + "jedanya setting Delay langkah macro di daftar Controls di bawah (bawaan 300 ms).",
                "Pick a mode and slot M1-M8, then tap the Vita buttons pressed "
                        + "together. An empty slot shows no macro button. "
                        + "Position/size/opacity/label are set while playing (edit positions). "
                        + "Built-in Frantic/Aerial are sequential (R first, then Triangle/Circle); "
                        + "the gap is the Macro step delay setting in the Controls list below (default 300 ms)."));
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
        divider.setText(t("SETTING CONTROLS LAIN", "OTHER CONTROLS SETTINGS"));
        divider.setTextColor(GOLD);
        divider.setTextSize(12);
        divider.setLetterSpacing(0.12f);
        divider.setPadding(0, Math.round(10 * density), 0, Math.round(4 * density));
        box.addView(divider);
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
        note.setText(t("Sama seperti menu " + tabLabel(tab) + " dalam game, tersinkron dua arah. "
                        + "Dari sini berlaku mulai Main berikutnya; chip di tiap baris = kapan terasa bila diubah dalam game.",
                "Same as the in-game " + tabLabel(tab) + " menu, synced both ways. "
                        + "From here it applies from the next Play; each row chip = when an in-game change is felt."));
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
            resetLowest.setText(t("Reset ke Lowest (terapkan ulang default Lowest)",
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
            rh.setText(t("Memilih Lowest hanya menulis default sekali; sesudah itu tiap item bisa diubah satu-satu dan tidak ditimpa saat Main. Reset ini menimpa lagi pilihan individual terkait Lowest.",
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
        for (SettingsStore.Def def : SettingsStore.byTab(tab)) {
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
                        t("Reset opacity tombol (", "Reset button opacity (") + mode + ")"};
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
            hint.setText(t("Posisi/ukuran/opacity/label per tombol diatur sambil bermain "
                            + "(edit posisi di dalam game); hasilnya tersimpan di file yang sama.",
                    "Per-button position/size/opacity/label are set while playing "
                            + "(edit positions in game); results are saved to the same file."));
            box.addView(hint);
        }
        if ("Help".equals(tab)) {
            Button resetAll = new Button(this);
            resetAll.setText(t("Reset semua setting ke default", "Reset all settings to defaults"));
            resetAll.setSingleLine(false);
            resetAll.setMinWidth(0);
            resetAll.setMinimumWidth(0);
            resetAll.setLayoutParams(new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT));
            styleValuePill(resetAll, false, density);
            resetAll.setOnClickListener(v -> showStyled(new AlertDialog.Builder(this)
                    .setTitle(t("Reset semua setting?", "Reset all settings?"))
                    .setMessage(t("Semua setting in-game kembali ke default. Save game dan identitas tidak dihapus.",
                            "All in-game settings return to defaults. Game saves and identity are not deleted."))
                    .setPositiveButton("Reset", (d, w) -> writeSettingAsync(() -> settingsStore.resetAll()))
                    .setNegativeButton(t("Batal", "Cancel"), null)));
            box.addView(resetAll);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setSmoothScrollingEnabled(true);
        scroll.setVerticalScrollBarEnabled(true);
        scroll.setScrollbarFadingEnabled(false);   /* v80: scroll selalu terlihat */
        scroll.addView(box);
        /* Tab pill seperti in-game, tetap terlihat saat daftar di-scroll:
         * Tampilan/Game/Kontrol/Performa/Bantuan (ID) atau Display/Game/
         * Controls/Performance/Help (EN). Tab aktif amber; ketuk tab lain
         * menutup dialog ini lalu membuka tab itu (setting sama persis).
         * Lebar berbobot sama + minWidth 0: aman 1600x720 s.d. 2400x1080. */
        final AlertDialog[] holder = new AlertDialog[1];
        LinearLayout tabBar = new LinearLayout(this);
        tabBar.setOrientation(LinearLayout.HORIZONTAL);
        tabBar.setPadding(pad, Math.round(8 * density), pad, Math.round(4 * density));
        for (String other : new String[] {"Display", "Performance", "Game", "Controls", "Help"}) {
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

    private void editSetting(SettingsStore.Def def, Button button) {
        String current = settingsStore.get(def.key);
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
         * dibulatkan ke 1/2/4/8/16 dan frame_rate ke 30/60 saat simpan. */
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
            if ("frame_rate".equals(def.key)) v = v < 37.5 ? 30 : v < 52.5 ? 45 : 60;
            if ("effect_scale".equals(def.key)) v = v < 0.625 ? 0.5 : v < 0.875 ? 0.75 : 1.0;
            if ("texture_budget_mb".equals(def.key)) v = Math.round(v / 32.0) * 32;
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
                        value = v < 37.5 ? "30" : v < 52.5 ? "45" : "60";
                    } else if ("effect_scale".equals(def.key)) {
                        value = v < 0.625 ? "0.5" : v < 0.875 ? "0.75" : "1";
                    } else if ("texture_budget_mb".equals(def.key)) {
                        value = Integer.toString((int) (Math.round(v / 32.0) * 32));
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
            rows.add(new PanelRow(t("Setting Game", "Game settings"), t("Sama seperti dalam game", "Same as in game"),
                    () -> showTabSettings("Game")));
            rows.add(new PanelRow(t("Setting Help", "Help settings"), t("Bahasa menu, reset setting", "Menu language, reset settings"),
                    () -> showTabSettings("Help")));
            rows.add(new PanelRow(t("Versi", "Version"), versionLabel(), null));
            /* v84: referensi build + kredit background, bisa diketuk (browser).
             * Kredit Naliylul tetap paling bawah (v80, diganti v132). */
            rows.add(new PanelRow(t("Referensi build: nativ-SP", "Build reference: nativ-SP"), "GitHub",
                    () -> openExternalUrl("https://github.com/Luufen/nativ-SP")));
            rows.add(new PanelRow("Background: Senran Kagura - Miyabi \u2014 Hyper///Soby", "Steam",
                    () -> openExternalUrl("https://steamcommunity.com/sharedfiles/filedetails/?id=1778727751")));
            rows.add(new PanelRow(t("Kredit", "Credit"), "Naliylul", null));   /* v80/v132: paling bawah SYSTEM */
            return new Panel("07", menuTitle(6),
                    t("Kirim log, import update / DLC dari "
                            + "ZIP (app/patch/addcont) atau PKG + work.bin, dan setting sistem.",
                      "Send log, import update / DLC from "
                            + "a ZIP (app/patch/addcont) or PKG + work.bin, and system settings."), 8, rows);
        });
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
                        + "bisa dimatikan/dihapus dari menu Update / DLC terpasang. Sifatnya eksperimental: "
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
                        + "DLC can be turned off/removed from the Installed update / DLC menu. It is "
                        + "experimental: update data may expect a new eboot. Update files also overwrite the "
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
     * bahasa UI diganti. v90: framegen bisa digabung dengan Native 45/60;
     * kombinasi tidak valid dilabeli apa adanya. */
    private volatile String fpsLabelCache = "30 FPS";
    private void refreshFpsLabelCache() {
        if (settingsStore == null) return;
        int frameRate = settingsStore.getInt("frame_rate", 30);
        int fg = settingsStore.getInt("framegen", 0);
        int mult = fg == 150 ? 150 : fg == 200 ? 200 : fg == 1 && frameRate == 30 ? 200 : 0;
        boolean valid = (frameRate == 30 && (mult == 150 || mult == 200))
                || ((frameRate == 45 || frameRate == 60) && mult == 200);
        String baseLabel = frameRate >= 60 ? "Native 60" : frameRate >= 45 ? "Native 45" : "30";
        fpsLabelCache = valid ? baseLabel + "\u2192" + (frameRate * mult / 100) + " FPS Framegen"
                : mult != 0 || fg != 0 ? baseLabel + " FPS (" + t("framegen tidak valid", "framegen invalid") + ")"
                : baseLabel + " FPS";
    }
    private String fpsLabel() { return fpsLabelCache; }

    private String renderLabel() {
        String render = getSharedPreferences("senran", MODE_PRIVATE).getString("render", "1x");
        if ("1_5x".equals(render)) return t("1,5x (1440x816)", "1.5x (1440x816)");
        if ("2x_penuh".equals(render)) return t("2x Penuh", "2x Full");
        if ("2x_pintar".equals(render)) return t("2x Pintar (3D 2x + efek 1x)", "2x Smart (3D 2x + effects 1x)");
        return "1x (default)";
    }

    private void showRenderSettings() {
        String[] labels = {
            t("1x (default) — 960x544, paling ringan; rekomendasi untuk framegen 30 ke 60",
              "1x (default) — 960x544, lightest; recommended for 30-to-60 framegen"),
            t("1,5x — 1440x816, di antara 1x dan 2x; framegen boleh",
              "1.5x — 1440x816, between 1x and 2x; framegen allowed"),
            t("2x Penuh — semua (3D + efek/2D) 1920x1080; paling berat, framegen bisa tapi menambah beban GPU",
              "2x Full — everything (3D + effects/2D) 1920x1080; heaviest, framegen works but adds GPU load"),
            t("2x Pintar — 3D 2x (1920x1080), efek/2D besar digambar 1x lalu digabung; lebih ringan dari 2x Penuh bila efeknya yang berat",
              "2x Smart — 3D at 2x (1920x1080), large effects/2D drawn at 1x then composited; lighter than 2x Full when effects are the heavy part")
        };
        String[] values = {"1x", "1_5x", "2x_penuh", "2x_pintar"};
        String render = getSharedPreferences("senran", MODE_PRIVATE).getString("render", "1x");
        int current = "1_5x".equals(render) ? 1 : "2x_penuh".equals(render) ? 2 : "2x_pintar".equals(render) ? 3 : 0;
        showStyled(new AlertDialog.Builder(this).setTitle("Render")
                .setSingleChoiceItems(labels, current, (d, which) -> {
                    writeSettingAsync(() -> settingsStore.exportRenderChoice(this, values[which]));
                    Toast.makeText(this, "Render " + labels[which].split(" —")[0]
                            + t(" dipakai mulai Main berikutnya dan menimpa skala resolusi di dalam game",
                                " applies from the next Play and overrides the in-game resolution scale"),
                            Toast.LENGTH_LONG).show();
                    d.dismiss();
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private String effectsLabel() {
        int v = settingsStore == null ? 0 : settingsStore.getInt("effects_mode", 0);
        return v == 1 ? t("Dikurangi", "Reduced") : v == 2 ? t("Mati", "Off") : t("Penuh", "Full");
    }

    private void showEffectsSettings() {
        String[] labels = {
            t("Penuh — semua efek seperti aslinya (default; Maksimal memaksa ini)",
              "Full — all effects as original (default; Maximum forces this)"),
            t("Dikurangi — separuh draw efek transparan dibuang (pilihan Lowest)",
              "Reduced — half the transparent effect draws dropped (the Lowest choice)"),
            t("Mati — draw efek transparan yang dites kedalaman dilewati; karakter, dunia, UI dan dialog tetap",
              "Off — transparent depth-tested effect draws are skipped; characters, world, UI and dialogue stay")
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
        return v == 1 ? t("Setengah", "Half") : v == 2 ? t("Mati", "Off") : t("Asli", "Native");
    }

    private void showShadowSettings() {
        String[] labels = {
            t("Asli — bayangan original seperti game/Vita3K (default; Maksimal memaksa ini)",
              "Native — the original shadow like the game/Vita3K (default; Maximum forces this)"),
            t("Setengah — bayangan diperbarui tiap dua frame, lebih ringan, telat satu frame",
              "Half — shadows update every second frame, lighter, one frame late"),
            t("Mati — tanpa bayangan, pass bayangan dilewati (paling ringan; pilihan Lowest)",
              "Off — no shadows, the shadow pass is skipped (lightest; the Lowest choice)")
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
        return v == 1 ? t("3D 0,75x (720x408), UI 1x", "3D 0.75x (720x408), UI 1x")
                : v == 2 ? t("3D 0,5x (480x272), UI 1x", "3D 0.5x (480x272), UI 1x")
                : t("1x (mati)", "1x (off)");
    }

    private void showSub3dSettings() {
        String[] labels = {
            t("1x (mati) — 3D penuh 960x544 seperti v115 (default di luar Lowest; Maksimal memaksa ini)",
              "1x (off) — full 960x544 3D as in v115 (default outside Lowest; Maximum forces this)"),
            t("3D 0,75x — dunia 3D 720x408 di-upscale, UI/HUD/tulisan tetap 1x (pilihan Lowest)",
              "3D 0.75x — 720x408 3D world upscaled, UI/HUD/text stay 1x (the Lowest choice)"),
            t("3D 0,5x — dunia 3D 480x272 di-upscale, paling ringan, 3D lebih lembut; UI/HUD/tulisan tetap 1x",
              "3D 0.5x — 480x272 3D world upscaled, lightest, softer 3D; UI/HUD/text stay 1x")
        };
        int current = Math.max(0, Math.min(2, settingsStore.getInt("sub3d_scale", 0)));
        showStyled(new AlertDialog.Builder(this).setTitle(t("Render 3D", "3D render"))
                .setSingleChoiceItems(labels, current, (d, which) -> {
                    writeSettingAsync(() -> settingsStore.setInt("sub3d_scale", which));
                    Toast.makeText(this, t("Render 3D ", "3D render ") + labels[which].split(" —")[0]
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
            "Cheat bawaan untuk game ini (PCSE00787 1.00), semua mati secara default. "
            + "Sakelar yang sama juga ada di dalam game (Game > Cheat), dan yang dinyalakan dicatat di log. "
            + "Cheat bisa merusak game/save — simpan salinan save dulu.\n\n"
            + "File cheat VitaCheat (.psv) milikmu juga bisa diimpor; sakelarnya tampil di dalam game, semua mati secara default."
            + (n > 0 ? "\n\nFile sekarang berisi " + n + " cheat." : "\n\nBelum ada file cheat."),
            "Built-in cheats for this game (PCSE00787 1.00), all off by default. "
            + "The same switches are in game (Game > Cheats), and enabled cheats are logged. "
            + "Cheats can break the game/saves — keep a copy of your saves first.\n\n"
            + "You can also import your own VitaCheat (.psv) cheat file; its switches appear in game, all off by default."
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
            "Mod dikelompokkan Umum / Karakter / Kostum / Lainnya. "
            + "Karakter dibuka lagi per karakter. Pencet kelompok untuk melihat "
            + "daftar modnya (nyala/mati, prioritas, hapus). "
            + "Prioritasnya global untuk semua mod: tombol Prioritas global di "
            + "bawah membuka semua mod dalam satu daftar untuk digeser melewati "
            + "grup/karakter lain.\n\n"
            + "Impor mod .zip data seperti app0, mod baru default MATI, berlaku mulai "
            + "Main berikutnya. Di dalam game (Game > MODS) pengelompokan yang sama. "
            + "Mod bisa merusak game/save — simpan salinan save dulu."
            + (store.updatePresent()
                ? "\n\nLapisan data update: " + (store.updateEnabled() ? "NYALA" : "MATI")
                  + " (di bawah semua mod; atur di SISTEM > Update / DLC terpasang)."
                : "")
            + (mods.isEmpty() ? "\n\nBelum ada mod terpasang." : ""),
            "Mods are grouped General / Character / Costume / Other. "
            + "Character opens again per character. Tap a group to see its mod "
            + "list (on/off, priority, delete). "
            + "Priority is global across all mods: the Global priority button "
            + "below opens every mod in one list so it can be moved past mods "
            + "from other groups/characters.\n\n"
            + "Import a mod .zip of app0-like data; new mods are OFF by default and "
            + "apply from the next Play. In game (Game > MODS) the same grouping. "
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
        msg.setText(t("Pencet nama karakter untuk daftar modnya. Ikaruga selalu ada untuk pilihan badan Miyabi.",
                      "Tap a character for its mod list. Ikaruga is always present for the Miyabi body options."));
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
                : group == ModStore.GROUP_KARAKTER ? ModStore.CHAR_NAMES[character]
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
            + ". Nyalakan/matikan, atur prioritas, atau hapus di sini; berlaku mulai "
            + "Main berikutnya. Nomor # di tiap baris adalah peringkat GLOBAL dari "
            + "semua mod (#1 menang bila dua mod mengubah file yang sama), bukan "
            + "nomor di grup ini. Tombol naik/turun menukar dengan mod tepat di "
            + "atas/bawahnya dalam urutan global — bisa mod grup/karakter lain, "
            + "jadi nomor # bisa berubah walau urutan di grup ini tetap. Untuk "
            + "melihat dan menggeser semua mod dalam satu daftar, pakai MODS > "
            + "Prioritas global. Di dalam game (Game > MODS) mod juga bisa "
            + "dinyalakan/dimatikan per karakter, berlaku load misi berikutnya."
            + (mods.isEmpty() ? "\n\nBelum ada mod di kelompok ini." : ""),
            "Mods in group " + groupName
            + ". Turn on/off, set priority, or delete here; applies from the next "
            + "Play. The # number on each row is its GLOBAL rank across all mods "
            + "(#1 wins when two mods change the same file), not its number in "
            + "this group. Up/down swaps with the mod directly above/below it in "
            + "the global order — that can be a mod from another group/character, "
            + "so the # can change while this group's order stays. To see and "
            + "move every mod in one list, use MODS > Global priority. "
            + "In game (Game > MODS) mods can also be switched "
            + "per character, applying at the next mission load."
            + (mods.isEmpty() ? "\n\nNo mods in this group yet." : "")));
        msg.setTextColor(INK);
        msg.setTextSize(14);
        box.addView(msg);
        AlertDialog[] holder = new AlertDialog[1];
        /* v122: pilihan badan mod Miyabi, sama dengan Game > MODS in-game
         * (settings.ini file game miyabi_body_normal/transform). */
        String[][] bodyRows = !(group == ModStore.GROUP_KARAKTER && character == 1)
                ? new String[0][0] : new String[][] {
            {"miyabi_body_normal", t("Mod Miyabi: badan Normal (Uniform/FreeCos)",
                                     "Miyabi mod: Normal body (Uniform/FreeCos)"), "0"},
            {"miyabi_body_transform", t("Mod Miyabi: badan Transform (Ninja)",
                                        "Miyabi mod: Transform body (Ninja)"), "1"}};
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
            boolean miyabi = settingsStore.getBool(br[0], "1".equals(br[2]));
            Button pick = new Button(this);
            pick.setText(miyabi ? "Miyabi" : "Ikaruga");
            styleValuePill(pick, miyabi, density);
            pick.setOnClickListener(v -> {
                try {
                    settingsStore.setBool(br[0], !miyabi);
                    toast(br[1] + ": " + (!miyabi ? "Miyabi" : "Ikaruga")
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
    private void showModsGlobal() {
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
            "Semua mod dalam satu daftar urutan prioritas global. #1 paling "
            + "atas menang bila dua mod mengubah file yang sama. Tombol "
            + "naik/turun menukar mod dengan mod tepat di atas/bawahnya, "
            + "termasuk mod grup/karakter lain. Nomor # yang sama tampil di "
            + "daftar grup karakter. Berlaku mulai Main berikutnya."
            + (mods.isEmpty() ? "\n\nBelum ada mod terpasang." : ""),
            "Every mod in one list in global priority order. #1 at the top "
            + "wins when two mods change the same file. Up/down swaps a mod "
            + "with the one directly above/below it, including mods from "
            + "other groups/characters. The same # number shows in the "
            + "character group lists. Applies from the next Play."
            + (mods.isEmpty() ? "\n\nNo mods installed yet." : "")));
        msg.setTextColor(INK);
        msg.setTextSize(14);
        box.addView(msg);
        AlertDialog[] holder = new AlertDialog[1];
        for (int i = 0; i < mods.size(); i++) {
            ModStore.Mod m = mods.get(i);
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(0, Math.round(6 * density), 0, Math.round(6 * density));
            TextView label = new TextView(this);
            StringBuilder sb = new StringBuilder();
            sb.append('#').append(i + 1).append("  ").append(m.displayName());
            if (m.version != null && !m.version.trim().isEmpty()) sb.append(" v").append(m.version.trim());
            if (m.author != null && !m.author.trim().isEmpty())
                sb.append(t(" oleh ", " by ")).append(m.author.trim());
            sb.append("\n").append(modGroupLabel(m))
              .append(" • ").append(m.files).append(t(" file, ", " files, "))
              .append(modSizeLabel(m.bytes));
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
                showModsGlobal();
            });
            row.addView(toggle);
            Button up = new Button(this);
            up.setText("↑");
            styleValuePill(up, false, density);
            up.setEnabled(i > 0);
            up.setOnClickListener(v -> moveMod(holder, m, -1, this::showModsGlobal));
            row.addView(up);
            Button down = new Button(this);
            down.setText("↓");
            styleValuePill(down, false, density);
            down.setEnabled(i < mods.size() - 1);
            down.setOnClickListener(v -> moveMod(holder, m, 1, this::showModsGlobal));
            row.addView(down);
            box.addView(row);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.addView(box);
        holder[0] = showStyled(new AlertDialog.Builder(this)
                .setTitle("MODS — " + t("Prioritas global", "Global priority"))
                .setView(scroll)
                .setPositiveButton(t("Impor mod .zip", "Import mod .zip"),
                        (d, w) -> chooseImporterFile(PICK_MOD))
                .setNegativeButton(t("Kembali", "Back"), (d, w) -> showModsSettings()), 0.92f);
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
                                    + " (MATI). Nyalakan di TAMPILAN > MODS; berlaku mulai Main berikutnya.",
                                "Mod imported: " + r.mod.displayName()
                                    + " (OFF). Turn it on in DISPLAY > MODS; applies from the next Play."));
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
        return "fullscreen".equals(a) ? "Fullscreen Hor+"
                : "21:9".equals(a) ? "21:9 Hor+"
                : t("Asli 16:9 (default)", "Original 16:9 (default)");
    }

    private void showAspectSettings() {
        String[] labels = {
            t("Asli 16:9 (default) — tampilan asli Vita 960x544, bar hitam di sisi layar lebar",
              "Original 16:9 (default) — original Vita 960x544 view, black bars on wide screens"),
            t("Fullscreen Hor+ — pandangan melebar mengisi layar, vertikal utuh; semuanya ikut melebar (menu, HUD, HP, kompas), hanya movie/cutscene tetap 16:9; render tetap 960x544 supaya ringan",
              "Fullscreen Hor+ — the view widens to fill the screen, height unchanged; everything widens (menus, HUD, HP, compass), only movies/cutscenes stay 16:9; rendering stays 960x544 to stay light"),
            t("21:9 Hor+ — pandangan melebar 21:9 tanpa stretch/gepeng, vertikal utuh, semuanya ikut melebar kecuali movie 16:9; di layar 20:9 ada bar tipis atas-bawah",
              "21:9 Hor+ — the view widens to 21:9 with no stretch/squash, height unchanged, everything widens except 16:9 movies; thin top/bottom bars on a 20:9 screen")
        };
        String curAspect = getSharedPreferences("senran", MODE_PRIVATE).getString("aspect", "asli");
        int current = "fullscreen".equals(curAspect) ? 1 : "21:9".equals(curAspect) ? 2 : 0;
        showStyled(new AlertDialog.Builder(this).setTitle(t("Layar", "Screen"))
                .setSingleChoiceItems(labels, current, (d, which) -> {
                    String choice = which == 1 ? "fullscreen" : which == 2 ? "21:9" : "asli";
                    writeSettingAsync(() -> settingsStore.exportAspectChoice(this, choice));
                    Toast.makeText(this, t("Layar ", "Screen ") + (which == 1 ? "Fullscreen Hor+" : which == 2 ? "21:9 Hor+" : t("Asli 16:9", "Original 16:9")) + t(" dipakai mulai Main berikutnya", " applies from the next Play"), Toast.LENGTH_LONG).show();
                    d.dismiss();
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private String hudLabel() {
        return getSharedPreferences("senran", MODE_PRIVATE).getBoolean("hud", true) ? t("Nyala", "On") : t("Mati", "Off");
    }

    private void showHudSettings() {
        String[] labels = {
            t("Nyala (default awal) — panel kecil kiri atas: GPU/CPU/RAM/PWR/TMP/FPS + grafik FPS hijau; pilihan HUD di dalam game menang atas ini",
              "On (initial default) — small top-left panel: GPU/CPU/RAM/PWR/TMP/FPS + green FPS graph; the in-game HUD choice wins over this"),
            t("Mati (default awal) — tanpa overlay performa; pilihan HUD di dalam game menang atas ini",
              "Off (initial default) — no performance overlay; the in-game HUD choice wins over this")
        };
        int current = getSharedPreferences("senran", MODE_PRIVATE).getBoolean("hud", true) ? 0 : 1;
        showStyled(new AlertDialog.Builder(this).setTitle(t("HUD performa", "Performance HUD"))
                .setSingleChoiceItems(labels, current, (d, which) -> {
                    writeSettingAsync(() -> settingsStore.exportHudChoice(this, which == 0));
                    Toast.makeText(this, "HUD " + (which == 0 ? t("nyala", "on") : t("mati", "off")) + t(" jadi default awal mulai Main berikutnya; pilihan di dalam game tetap menang", " becomes the initial default from the next Play; the in-game choice still wins"), Toast.LENGTH_LONG).show();
                    d.dismiss();
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private String presetValue() {
        return getSharedPreferences("senran", MODE_PRIVATE).getString("preset", "seimbang");
    }

    private String presetLabel() {
        if ("lowest".equals(presetValue())) return "Lowest";
        if ("maksimal".equals(presetValue())) return t("Maksimal (tanpa pangkas)", "Maximum (no cuts)");
        if ("vita3k".equals(presetValue())) return "Vita3K-like (2x bilinear)";
        return "performa".equals(presetValue()) ? t("Performa", "Performance") : t("Seimbang (kualitas sama)", "Balanced (same quality)");
    }

    /* Ringkasan isi tiap preset, ditampilkan sesudah memilih supaya jelas apa yang
     * dinyalakan/dimatikan/ditimpa. Harus sama persis dengan env di NativActivity. */
    private String presetSummary(String preset) {
        if ("lowest".equals(preset)) return t(
            "Preset paling ringan. Memilih Lowest menulis default ini SEKALI; sesudah itu tiap item bisa diubah satu-satu di setting Display/Performance dan tidak ditimpa saat Main:\n"
            + "\u2022 Render utama tetap 1x (960x544); dunia 3D 0,75x (720x408, prototipe v116) di-upscale, UI/HUD/tulisan tetap 1x. Bisa diubah satu-satu ke 1x atau 3D 0,5x.\n"
            + "\u2022 Efek Dikurangi: separuh draw efek transparan dibuang. Bayangan Mati: pass bayangan dilewati. Keduanya bisa diubah satu-satu sesudahnya (Efek Penuh/Dikurangi/Mati, Bayangan Asli/Setengah/Mati).\n"
            + "\u2022 Present ringan: pass penajaman/Smart Enhance fullscreen dilewati dan FXAA mati (v97), jadi present tinggal upscale bilinear. FXAA bisa dinyalakan lagi satu-satu.\n"
            + "\u2022 Smart Enhance mati, penajaman 0, filter tekstur 1x, framegen mati, layar Asli 16:9.\n"
            + "\u2022 Cache tekstur 256 MB, penempatan thread Dinamis penuh (termasuk 2 inti besar), backend audio Cubeb latensi Stabil.\n"
            + "Kompromi visual: 3D lebih lembut (0,75x), efek lebih lembut/separuh partikel kecil, tanpa bayangan, warna/ketajaman filter mati, tekstur miring kurang tajam. UI/HUD/tulisan tetap 960x544.\n"
            + "Opacity/background HUD tidak diubah preset ini; atur sendiri di Performance.",
            "The lightest preset. Selecting Lowest writes these defaults ONCE; afterwards each item is individually adjustable in Display/Performance settings and is not overwritten on Play:\n"
            + "\u2022 Main render stays 1x (960x544); the 3D world renders at 0.75x (720x408, v116 prototype) and is upscaled, UI/HUD/text stay 1x. Individually adjustable to 1x or 3D 0.5x.\n"
            + "\u2022 Effects Reduced: half the transparent effect draws dropped. Shadow Off: the shadow pass is skipped. Both are individually adjustable afterwards (Effects Full/Reduced/Off, Shadow Native/Half/Off).\n"
            + "\u2022 Lean present: the full-screen sharpening/Smart Enhance pass is skipped and FXAA is off (v97), so present is just a bilinear upscale. FXAA can be turned back on individually.\n"
            + "\u2022 Smart Enhance off, sharpening 0, texture filtering 1x, framegen off, Original 16:9 screen.\n"
            + "\u2022 Texture cache 256 MB, full Dynamic thread placement (including 2 big cores), Cubeb audio backend with Stable latency.\n"
            + "Visual trade-offs: softer 3D (0.75x), softer effects/half the small particles, no shadows, no colour/sharpness filter, less sharp angled textures. UI/HUD/text stay 960x544.\n"
            + "HUD opacity/background are not changed by this preset; set them in Performance.");
        if ("maksimal".equals(preset)) return t(
            "Tidak ada yang dipangkas:\n"
            + "• Render 2x Penuh (1920x1080) — 3D, efek, 2D dan tulisan semua 2x; tanpa mode Pintar/dynamic. Menimpa pilihan Render untuk Main ini.\n"
            + "• FXAA penuh nyala (bukan FXAA Fast) + sharpen nyala.\n"
            + "• Anisotropic filtering 16x (tertinggi).\n"
            + "• Bayangan Asli (shadow asli Vita 1 tap, sama seperti game/Vita3K) dan Efek Penuh dipaksa; pilihan tersimpan tidak dihapus dan berlaku lagi di preset lain. Post cepat mati.\n"
            + "• Framegen mengikuti setting di dalam game, termasuk di 2x (default mati).\n"
            + "• Layar (Asli 16:9 / Fullscreen Hor+) tetap pilihan terpisah.\n"
            + "Paling berat: FPS bisa turun, terutama banyak musuh/efek.\n"
            + "Catatan: bila mode render (Penuh/Pintar) atau sharpen pernah diganti di menu dalam game, nilai tersimpan itu tetap menang atas preset — samakan ke Penuh dan sharpen nyala di menu bila perlu.",
            "Nothing is cut:\n"
            + "• Render 2x Full (1920x1080) — 3D, effects, 2D and text all at 2x; no Smart/dynamic mode. Overrides the Render choice for this Play.\n"
            + "• Full FXAA on (not FXAA Fast) + sharpen on.\n"
            + "• Anisotropic filtering 16x (highest).\n"
            + "• Shadow Native (original Vita 1-tap shadow, same as the game/Vita3K) and Effects Full are forced; saved choices are kept and apply again in other presets. Fast post off.\n"
            + "• Framegen follows the in-game setting, including at 2x (off by default).\n"
            + "• Screen (Original 16:9 / Fullscreen Hor+) stays a separate choice.\n"
            + "Heaviest: FPS can drop, especially with many enemies/effects.\n"
            + "Note: if the render mode (Full/Smart) or sharpen was changed in the in-game menu, that saved value still wins over the preset — set it to Full with sharpen on in the menu if needed.");
        if ("vita3k".equals(preset)) return t(
            "Meniru jalur Vita3K yang terbukti di log:\n"
            + "• Render 2x Penuh (1920x1080), menimpa pilihan Render.\n"
            + "• Present bilinear seperti texture viewport Vita3K: FXAA + sharpen mati.\n"
            + "• Aniso 1x, shadow asli Vita 1 tap, framegen mengikuti setting.\n"
            + "• Perbaikan scene berlaku juga di Seimbang; preset ini hanya menyamakan present/post.\n"
            + "Catatan: nilai sharpen tersimpan di menu dalam game dapat tetap menang; matikan sharpen di menu bila masih terlihat.",
            "Mimics the Vita3K path proven in the logs:\n"
            + "• Render 2x Full (1920x1080), overrides the Render choice.\n"
            + "• Bilinear present like Vita3K's viewport texture: FXAA + sharpen off.\n"
            + "• Aniso 1x, original Vita 1-tap shadow, framegen follows the setting.\n"
            + "• Scene fixes also apply in Balanced; this preset only matches present/post.\n"
            + "Note: a saved sharpen value in the in-game menu can still win; turn sharpen off in the menu if it still shows.");
        if ("performa".equals(preset)) return t(
            "• FXAA dimatikan; sharpen default mati (nilai sharpen tersimpan di menu dalam game tetap menang).\n"
            + "• Shadow asli Vita 1 tap (soft dimatikan).\n"
            + "• Render mengikuti pilihan Render; framegen mengikuti setting dalam game.\n"
            + "Kompromi kualitas post saja, demi FPS.",
            "• FXAA off; sharpen off by default (a saved sharpen value in the in-game menu still wins).\n"
            + "• Original Vita 1-tap shadow (soft off).\n"
            + "• Render follows the Render choice; framegen follows the in-game setting.\n"
            + "A post-quality compromise only, for FPS.");
        return t(
            "• FXAA + sharpen mengikuti setting dalam game (default FXAA nyala, sharpen 0,35).\n"
            + "• Shadow mengikuti pilihan Shadow (default asli Vita).\n"
            + "• Render mengikuti pilihan Render; framegen mengikuti setting dalam game.\n"
            + "Kualitas sama, perbaikan kode/runtime saja.",
            "• FXAA + sharpen follow the in-game settings (default FXAA on, sharpen 0.35).\n"
            + "• Shadow follows the Shadow choice (default original Vita).\n"
            + "• Render follows the Render choice; framegen follows the in-game setting.\n"
            + "Same quality, code/runtime fixes only.");
    }

    /* Lowest/reset: writes the Lowest defaults once (applyLowest also
     * sets preset/render/shadow/aspect prefs). Re-applying overwrites the
     * individual Lowest-related choices, so it always confirms first. */
    private void confirmApplyLowest() {
        boolean already = "lowest".equals(presetValue());
        showStyled(new AlertDialog.Builder(this)
                .setTitle(already ? t("Reset ke Lowest?", "Reset to Lowest?")
                        : t("Pakai preset Lowest?", "Use the Lowest preset?"))
                .setMessage(presetSummary("lowest")
                        + t("\n\n" + (already
                                ? "Reset ini menerapkan ulang default dan menimpa pilihan individual terkait Lowest. Berlaku mulai Main berikutnya."
                                : "Default ditulis sekali sekarang; sesudah itu ubah tiap item satu-satu di Display/Performance. Berlaku mulai Main berikutnya."),
                            "\n\n" + (already
                                ? "This reset reapplies the defaults and overwrites individual Lowest-related choices. Applies from the next Play."
                                : "Defaults are written once now; afterwards change each item individually in Display/Performance. Applies from the next Play.")))
                .setPositiveButton(already ? t("Reset ke Lowest", "Reset to Lowest")
                        : t("Pakai Lowest", "Use Lowest"), (d, w) -> {
                    writeSettingAsync(() -> settingsStore.applyLowest(this));
                    toast(t("Lowest diterapkan; berlaku mulai Main berikutnya.",
                            "Lowest applied; takes effect from the next Play."));
                })
                .setNegativeButton(t("Batal", "Cancel"), null));
    }

    private void showPresetSettings() {
        String[] labels = {
            t("Seimbang (default) — post/shadow/render/framegen/Native 60 mengikuti setting masing-masing (framegen dan Native 60 saling eksklusif); perbaikan kode/runtime saja",
              "Balanced (default) — post/shadow/render/framegen/Native 60 follow their own settings (framegen and Native 60 are mutually exclusive); code/runtime fixes only"),
            t("Performa — FXAA + sharpen dimatikan, shadow asli Vita, render mengikuti pilihan Render (kompromi kualitas post saja)",
              "Performance — FXAA + sharpen off, original Vita shadow, render follows the Render choice (post-quality compromise only)"),
            t("Maksimal — tanpa pangkas: 2x Penuh (3D+efek+2D), FXAA penuh, sharpen, aniso 16x, Bayangan Asli, Efek Penuh, Post cepat mati; framegen/Native 60 mengikuti setting dan saling eksklusif (2x tidak direkomendasikan untuk Native 60); menimpa Render & Shadow, tidak menimpa frame rate",
              "Maximum — no cuts: 2x Full (3D+effects+2D), full FXAA, sharpen, aniso 16x, Shadow Native, Effects Full, fast post off; framegen/Native 60 follow the setting and are mutually exclusive (2x not recommended for Native 60); overrides Render & Shadow, not frame rate"),
            t("Vita3K-like — 2x Penuh + present bilinear (FXAA/sharpen mati), aniso 1x, shadow asli; framegen/Native 60 mengikuti setting dan saling eksklusif; seperti Vita3K di log",
              "Vita3K-like — 2x Full + bilinear present (FXAA/sharpen off), aniso 1x, original shadow; framegen/Native 60 follow the setting and are mutually exclusive; like Vita3K in the logs"),
            t("Lowest — paling ringan: render 1x + 3D 0,75x (UI 1x), Efek Dikurangi, Bayangan Mati, thread Dinamis, present ringan + FXAA mati, Smart Enhance/sharpen mati, aniso 1x, framegen mati, Asli 16:9; Native 60 tidak diubah preset (tidak direkomendasikan di preset ini); tiap item bisa diubah satu-satu",
              "Lowest — lightest: 1x render + 3D 0.75x (UI 1x), Effects Reduced, Shadow Off, Dynamic threads, lean present + FXAA off, Smart Enhance/sharpen off, aniso 1x, framegen off, Original 16:9; Native 60 is not changed by the preset (not recommended with this preset); each item individually adjustable")
        };
        String[] values = {"seimbang", "performa", "maksimal", "vita3k", "lowest"};
        String[] names = {t("Seimbang", "Balanced"), t("Performa", "Performance"), t("Maksimal", "Maximum"), "Vita3K-like", "Lowest"};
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
                return new Panel("07", menuTitle(6),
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
            return new Panel("07", menuTitle(6),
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
                        toast(t("Gagal kirim log", "Could not send log"));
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
            }
            final boolean sent = ok;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                setSettingsBusy(null);
                toast(sent ? t("Log terkirim", "Log sent")
                           : t("Gagal kirim log", "Could not send log"));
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
        final String number;
        final String title;
        final String desc;
        final int colorIndex;
        final java.util.List<PanelRow> rows;
        Panel(String number, String title, String desc, int colorIndex,
              java.util.List<PanelRow> rows) {
            this.number = number; this.title = title; this.desc = desc;
            this.colorIndex = colorIndex; this.rows = rows;
        }
    }

    /* v45 kartu menu vertikal, v47 video background, v120 tema plate
     * sakura emas/merah sesuai mockup Nelliel: judul kiri atas, spek
     * plate chevron kanan atas, MAIN plate besar terpilih + plate kecil
     * GRAFIK..SISTEM kolom kiri, Miyabi/video tetap terlihat di kanan,
     * petunjuk + bar geser/ketuk di bawah. Tekstur dari sheet kiriman
     * Nelliel, di-crop jadi assets/launcher/plate_*.png dkk. Menu hanya
     * fitur yang benar ada: Play, Graphics, Performance, Display,
     * Controls, Language, Driver, System (export/import). */
    private final class CardMenuView extends View {
        private final int titleCount = 8;   /* v185 MAIN, GRAFIK..SISTEM (tanpa FREE BATTLE) */
        /* Aksen per menu (fallback plate + indikator scroll): crimson,
         * emas, sakura, gading, perunggu. */
        private final int[][] colors = {
            {196, 30, 42}, {178, 24, 38}, {212, 175, 55}, {232, 184, 75},
            {244, 143, 177}, {245, 240, 230}, {219, 112, 147},
            {176, 141, 87}, {196, 30, 42}};
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        /* v120 tekstur plate; null bila aset gagal dimuat -> fallback
         * gambar prosedural, menu tetap berfungsi. */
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

        private String subtitle(int i) {
            switch (i) {
                case 0: return renderLabel() + "  ·  " + fpsLabel() + "  ·  " + aspectLabel();
                case 1: return t("Panel native  ·  boot di belakang", "Native panel  ·  boots behind it");
                case 2: return renderLabel() + "  ·  " + shadowLabel();
                case 3: return "HUD " + hudLabel() + "  ·  " + presetLabel();
                case 4: return aspectLabel();
                case 5: return "Emulator / Macro / Mobile  ·  " + macroSummaryLabel();
                case 6: return "UI " + (uiEnglish() ? "English" : "Indonesia")
                        + "  ·  " + t("Game ", "Game ") + languageLabelCache;
                case 7: return driverLabel();
                default: return "Export / import  ·  " + versionLabel();
            }
        }
        private String hint(int i) {
            switch (i) {
                case 0: return t("Mulai game dengan setting sekarang.", "Start the game with the current settings.");
                case 1: return t("Langsung start: panel Free Battle native tampil sambil game memuat di belakang. Pilih pemain, musuh, tempat, dan slot save (default terbaru), lalu Mulai masuk battle.",
                        "Starts right away: the native Free Battle panel shows while the game loads behind it. Pick player, enemy, place and save slot (latest by default), then Start goes into battle.");
                case 2: return t("Render dan shadow. Preset di Performa.", "Render and shadow. Preset in Performance.");
                case 3: return t("Preset performa dan HUD.", "Performance preset and HUD.");
                case 4: return t("Rasio layar dan Smart Enhance.", "Screen ratio and Smart Enhance.");
                case 5: return t("Mode tombol, macro kustom, dan touchscreen.", "Button modes, custom macros, and touchscreen.");
                case 6: return t("Bahasa UI launcher dan teks game (terpisah).", "Launcher UI and game text language (separate).");
                case 7: return t("Driver GPU sistem atau kustom.", "System or custom GPU driver.");
                default: return t("Kirim log, import update / DLC.", "Send log, import update / DLC.");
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
                        115);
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
            /* v120 judul mockup: SENRAN KAGURA emas + sakura + divider,
             * ESTIVAL VERSUS putih miring besar, PORT NATIVE di bawah. */
            paint.setShadowLayer(5 * d, 0, 2 * d, Color.argb(175, 0, 0, 0));
            paint.setColor(GOLD);
            paint.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
            paint.setTextSize(h * 0.026f); paint.setLetterSpacing(0.10f);
            cv.drawText("SENRAN KAGURA", x, h * 0.078f, paint);
            float titleW = paint.measureText("SENRAN KAGURA");
            paint.setLetterSpacing(0f);
            paint.setShadowLayer(0, 0, 0, 0);
            float iconS = h * 0.036f;
            float iconX = x + titleW + 14 * d;
            drawBitmapFit(cv, sakuraGold,
                    new RectF(iconX, h * 0.078f - iconS * 0.82f, iconX + iconS, h * 0.078f + iconS * 0.18f),
                    255);
            float divX = iconX + iconS + 10 * d;
            drawDivider(cv, new RectF(divX, h * 0.062f, divX + w * 0.085f, h * 0.078f), 235);
            paint.setShadowLayer(5 * d, 0, 2 * d, Color.argb(175, 0, 0, 0));
            paint.setColor(Color.WHITE);
            paint.setTextSize(h * 0.054f); paint.setLetterSpacing(0.01f);
            paint.setTypeface(Typeface.create("sans-serif-black", Typeface.BOLD_ITALIC));
            cv.drawText("ESTIVAL VERSUS", x - 2 * d, h * 0.142f, paint);
            paint.setTypeface(Typeface.DEFAULT); paint.setTextSize(h * 0.021f);
            paint.setLetterSpacing(0.14f);
            paint.setColor(Color.argb(235, 255, 255, 255));
            cv.drawText(t("PORT NATIVE  ·  PCSE00787", "NATIVE PORT  ·  PCSE00787"), x, h * 0.186f, paint);
            paint.setLetterSpacing(0f);
            /* Spek kanan atas di plate chevron (bleed ke tepi kanan
             * seperti mockup) + driver di bawahnya rata kanan. */
            String info1 = renderLabel() + "  ·  " + fpsLabel();
            String info2 = "Driver: " + driverLabel();
            paint.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
            paint.setTextSize(h * 0.021f);
            float right = w - marginX(w) * 0.82f;
            String info1Fit = fit(info1, w * 0.30f);
            float plateW = Math.min(w * 0.36f,
                    Math.max(w * 0.175f, paint.measureText(info1Fit) + 96 * d));
            RectF chev = new RectF(w - plateW, h * 0.036f, w + 8 * d, h * 0.088f);
            if (plateChevron != null) drawPlate(cv, plateChevron, chev, 245, 150, 40);
            else drawPlateFallback(cv, chev, 0.95f);
            paint.setColor(Color.WHITE);
            cv.drawText(info1Fit, right - paint.measureText(info1Fit), h * 0.070f, paint);
            paint.setTypeface(Typeface.DEFAULT);
            paint.setColor(Color.argb(225, 255, 255, 255));
            paint.setTextSize(h * 0.018f);
            String info2Fit = fit(info2, w * 0.34f);
            cv.drawText(info2Fit, right - paint.measureText(info2Fit), h * 0.120f, paint);
            paint.setShadowLayer(0, 0, 0, 0);
        }

        /* v120 footer mockup: petunjuk berikon sakura emas di atas bar
         * bawah arang bergaris emas; teks aksi emas di dalam bar.
         * desc maks 3 baris (panel), baris terakhir di 0,902h. */
        private void drawFooter(Canvas cv, float w, float h, String desc, String action) {
            float d = getResources().getDisplayMetrics().density;
            float x = marginX(w);
            float barTop = h * 0.932f;
            paint.setStyle(Paint.Style.FILL);
            paint.setShader(null);
            paint.setColor(Color.argb(208, 30, 26, 24));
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
            float firstBaseline = h * 0.902f - (descLines.size() - 1) * h * 0.030f;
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
            /* v120 geometri mockup: plate kecil ~0,205w, plate terpilih
             * membesar ~0,37w dan ~2,25x tinggi plate kecil; semua menu
             * tetap terlihat, geser/ketuk sama seperti sebelumnya. */
            float smallW = w * 0.205f;
            float mainW = w * 0.370f;
            float top = h * 0.238f, bottom = h * 0.818f;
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
                int plateAlpha = (int) (238 + 17 * focus);
                if (plateSmall != null) drawPlate(cv, plateSmall, r, plateAlpha, 190, 200);
                else drawPlateFallback(cv, r, plateAlpha / 255f);
                /* Plate MAIN (strip merah + play) memudar masuk mengikuti
                 * fokus, jadi transisi geser tetap mulus. */
                if (focus > 0.02f && plateMain != null)
                    drawPlate(cv, plateMain, r, (int) (focus * 255), 320, 280);
                if (pressedRow == i) {
                    paint.setColor(Color.argb(34, 255, 244, 214));
                    cv.drawRoundRect(r, 12 * d, 12 * d, paint);
                }
                float titleSize = h * (0.027f + 0.023f * focus);
                /* Judul plate kecil mulai sesudah ornamen sakura kiri
                 * (~30% lebar), judul terpilih dekat strip merah (~9,5%). */
                float titleX = r.left + r.width() * (0.30f - 0.205f * focus);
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
                    float stripW = Math.min(r.width() * 0.68f, paint.measureText(sub) + 30 * d);
                    RectF strip = new RectF(titleX - 10 * d, titleBaseline + h * 0.012f,
                            titleX - 10 * d + stripW, titleBaseline + h * 0.047f);
                    paint.setShader(new LinearGradient(strip.left, 0, strip.right, 0,
                            Color.argb((int) (focus * 238), 178, 24, 38),
                            Color.argb((int) (focus * 190), 120, 12, 24), Shader.TileMode.CLAMP));
                    cv.drawRoundRect(strip, 4 * d, 4 * d, paint);
                    paint.setShader(null);
                    paint.setColor(Color.argb((int) (focus * 255), 255, 255, 255));
                    cv.drawText(sub, titleX + 4 * d, strip.centerY() + h * 0.0075f, paint);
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
            backRect.set(x0 - 8 * d, h * 0.212f, x0 + 130 * d, h * 0.262f);
            paint.setShadowLayer(4 * d, 0, 1.5f * d, Color.argb(180, 0, 0, 0));
            paint.setColor(GOLD);
            paint.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
            paint.setTextSize(h * 0.020f); paint.setLetterSpacing(0.22f);
            cv.drawText(t("‹ KEMBALI", "‹ BACK"), x0, h * 0.248f, paint);
            paint.setLetterSpacing(0f);
            paint.setTextSize(h * 0.020f);
            paint.setColor(GOLD);
            cv.drawText(panel.number, x0, h * 0.318f, paint);
            paint.setTypeface(Typeface.create("sans-serif-black", Typeface.BOLD_ITALIC));
            paint.setTextSize(h * 0.047f);
            paint.setColor(Color.WHITE);
            float titleX = x0 + 42 * d;
            String title = fit(panel.title, colW - 42 * d);
            cv.drawText(title, titleX, h * 0.322f, paint);
            if (dividerGold != null)
                drawDivider(cv, new RectF(titleX, h * 0.330f,
                        titleX + Math.min(colW * 0.92f, paint.measureText(title) + 170 * d),
                        h * 0.346f), 240);
            else
                brush(cv, titleX, h * 0.332f,
                        Math.min(colW * 0.98f, paint.measureText(title) + 150 * d),
                        h * 0.014f, col, 0.9f);
            paint.setShadowLayer(0, 0, 0, 0);
            /* Baris setting: plate sakura kecil, label kiri, nilai kanan. */
            float top = h * 0.362f, bottom = h * 0.818f;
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
                case 4: showControlsInfo(); break;
                case 5: showLanguageSettings(); break;
                case 6: showGpuSettings(); break;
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
                    float top = h * 0.362f, rowH = h * 0.080f, gap = h * 0.011f, bottom = h * 0.818f;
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
                            float step = h * 0.586f / 9.15f;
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
