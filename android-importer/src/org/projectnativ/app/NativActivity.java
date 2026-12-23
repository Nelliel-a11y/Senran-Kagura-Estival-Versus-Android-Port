/* The Activity of a game exported by vitarecomp export-apk (pipeline/apk.py): SDL's own (SDLActivity: the window, input,
 * sound, the libraries SDL3 and main), plus the game's start as `vitarecomp run` gives it -- read from the APK's
 * assets/nativ/launch.txt:
 *   arg <value>          one argument of the game's main (its image, entry, import budget)
 *   env <NAME>=<value>   one setting of its environment
 * "$FILES" in a value is where the game's images are (the app's own files folder: assets/nativ/ copied there once per
 * APK), "$DATA" its data folder (the app's external files folder, Android/data/<package>/files: fs/app0 pushed there,
 * its saves, settings and logs). NATIV_DATA names the data folder for the game (runtime/core/main.c changes into it). */
package org.projectnativ.app;

import android.content.pm.ActivityInfo;
import android.graphics.Color;
import android.os.Build;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.content.res.AssetManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.system.Os;
import android.view.Display;
import android.view.Surface;
import android.util.Log;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Locale;

import org.libsdl.app.SDLActivity;

public class NativActivity extends SDLActivity {
    private static final String TAG = "Nativ";
    private final ArrayList<String> args = new ArrayList<>();

    private static void unsetEnv(String name) {
        try { Os.unsetenv(name); } catch (Exception ignored) { }
    }

    /* v50: activity game harus immersive edge-to-edge sendiri. Launcher v49
     * sudah decorFitsSystemWindows=false + cutout ALWAYS; tanpa perlakuan yang
     * sama di sini SDLActivity memasang surface sesudah inset status bar,
     * sehingga frame/HUD/toast bergeser ke bawah dan bagian atas hitam
     * (screenshot Nelliel v49), walau native kemudian meminta fullscreen.
     * Insets dikonsumsi dan layout/surface dipaksa MATCH_PARENT supaya
     * swapchain selalu mulai di (0,0) dan mengisi 2400x1080 penuh. */
    private void applyGameImmersive() {
        Window window = getWindow();
        if (window == null) return;
        window.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        window.clearFlags(WindowManager.LayoutParams.FLAG_FORCE_NOT_FULLSCREEN);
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
        decor.setPadding(0, 0, 0, 0);
        decor.setOnApplyWindowInsetsListener((v, insets) -> WindowInsets.CONSUMED);
        if (Build.VERSION.SDK_INT >= 30) {
            window.setDecorFitsSystemWindows(false);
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
        if (mLayout != null) {
            mLayout.setPadding(0, 0, 0, 0);
            mLayout.setOnApplyWindowInsetsListener((v, insets) -> WindowInsets.CONSUMED);
            ViewGroup.LayoutParams mlp = mLayout.getLayoutParams();
            if (mlp != null) {
                mlp.width = ViewGroup.LayoutParams.MATCH_PARENT;
                mlp.height = ViewGroup.LayoutParams.MATCH_PARENT;
                mLayout.setLayoutParams(mlp);
            }
        }
        if (mSurface != null) {
            mSurface.setPadding(0, 0, 0, 0);
            mSurface.setOnApplyWindowInsetsListener((v, insets) -> WindowInsets.CONSUMED);
            ViewGroup.LayoutParams slp = mSurface.getLayoutParams();
            if (slp == null) {
                mSurface.setLayoutParams(new ViewGroup.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.MATCH_PARENT));
            } else {
                slp.width = ViewGroup.LayoutParams.MATCH_PARENT;
                slp.height = ViewGroup.LayoutParams.MATCH_PARENT;
                mSurface.setLayoutParams(slp);
            }
        }
        decor.requestApplyInsets();
    }

    private void applyGameImmersiveSoon() {
        applyGameImmersive();
        View decor = getWindow() != null ? getWindow().getDecorView() : null;
        if (decor != null) {
            // SDLActivity.onCreate memasang setWindowStyle(false) async dan
            // native fullscreen menyusul; terapkan lagi sesudah keduanya.
            decor.post(this::applyGameImmersive);
            decor.postDelayed(this::applyGameImmersive, 100);
            decor.postDelayed(this::applyGameImmersive, 500);
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) { applyGameImmersiveSoon(); applyRefreshVote(true); }
    }

    @Override
    protected void onCreate(Bundle state) {
        applyGameImmersive();
        // Game selalu landscape (permintaan Nelliel): manifest sudah sensorLandscape,
        // tetapi SDL menimpa orientasi saat window resizable dibuat tanpa hint.
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        try { prepare(); } catch (Exception e) { Log.e(TAG, "the game's start could not be prepared", e); }
        prepareDriver();
        super.onCreate(state);
        applyGameImmersiveSoon();
    }

    private void prepareDriver() {
        String id = getIntent().getStringExtra(DriverStore.EXTRA_DRIVER);
        if (id == null) {
            Log.i(TAG, "Using the system Vulkan driver");
            return;
        }
        DriverStore.Driver driver = new DriverStore(this).find(id);
        Log.i(TAG, "driver v112: requested custom driver id=" + id
                + (driver != null ? " name=" + driver.label + " library=" + driver.library
                        + " path=" + driver.directory.getAbsolutePath() + " family=" + driver.family
                        : " (not found)"));
        try {
            if (driver != null) {
                String hooks = getApplicationInfo().nativeLibraryDir + File.separator;
                System.loadLibrary("nativ_vulkan");
                if (DriverStore.activate(hooks, driver.directory.getAbsolutePath() + File.separator,
                                         driver.library, driver.family)) {
                    Os.setenv("SDL_VULKAN_LIBRARY", hooks + DriverStore.LOADER, true);
                    Os.setenv("NATIV_CUSTOM_VULKAN", "1", true);
                    Os.setenv("NATIV_CUSTOM_DRIVER_LABEL", driver.label, true);   /* v156: nama driver sebenarnya untuk marker fallback */
                    Log.i(TAG, "driver v112: custom driver activated: " + driver.label
                            + " (" + driver.library + ")");
                    return;
                }
            }
        } catch (Exception | LinkageError e) {
            Log.w(TAG, "Could not start the selected Vulkan driver", e);
        }
        Log.w(TAG, "driver v112: custom Vulkan driver unavailable"
                + (driver != null ? " (" + driver.label + ", " + driver.library + ")" : "")
                + ". Using the system Vulkan driver.");
        Toast.makeText(this, "Driver GPU kustom tidak tersedia" + (driver != null ? " (" + driver.label + ")" : "") + ". Memakai driver sistem. / Custom GPU driver unavailable" + (driver != null ? " (" + driver.label + ")" : "") + ". Using the system driver.", Toast.LENGTH_LONG).show();
    }

    private volatile PerfHint perfHint;

    @Override
    protected void onResume() {
        super.onResume();
        // ADPF Java API ada di Android 12+; Android 11 (G85) melewati
        // PerfHint sama sekali. prepare() sudah membaca launch.txt di
        // onCreate, jadi auto ON Android 12+ / toggle adpf=0 sudah berlaku.
        if (Build.VERSION.SDK_INT >= 31) {
            if (perfHint == null) perfHint = new PerfHint(this);
            perfHint.start();
        }
        // Kembali dari background/menu tetap landscape + immersive penuh.
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        applyGameImmersiveSoon();
        startRefreshVotePoll();
    }

    @Override
    protected void onPause() {
        if (Build.VERSION.SDK_INT >= 31 && perfHint != null) perfHint.stop();
        stopRefreshVotePoll();
        super.onPause();
    }

    private boolean perfHintNullSaid;

    /** Called from native code (display.c) once per presented guest frame.
     * producers: "main:tid,CThread:tid,..." host TID produsen dari registry
     * kernel saat berubah, null bila tidak berubah (vc240). Returns queued
     * adpf: event lines (or null) for native to write to session.log;
     * Java stderr does not reach that file. */
    public String perfFrame(String producers) {
        PerfHint hint = perfHint;
        if (hint != null) return hint.frame(producers);
        if (!perfHintNullSaid) {
            perfHintNullSaid = true;
            return "    adpf: native gate ON but PerfHint not created "
                    + "(SDK " + Build.VERSION.SDK_INT + ", onResume not run yet?)\n";
        }
        return null;
    }

    /* Refresh-rate vote (panel 120 Hz terkunci 60 di Native/framegen
     * 90/120): guest + pacing native submit 90/120, tetapi tanpa vote
     * banyak OEM menahan app tak dikenal di mode 60 Hz walau panelnya
     * 120 Hz, jadi SurfaceFlinger hanya latch 60 frame unik/detik.
     * Saat target output >60 (frame_rate 90/120, atau framegen
     * 45->90 / 60->120) minta mode resolusi-sama terkecil >= target
     * (tidak ada: tertinggi resolusi-sama, log jujur) lewat
     * preferredDisplayModeId + preferredRefreshRate +
     * Surface.setFrameRate. Target <=60: vote dibersihkan persis
     * perilaku lama (hemat). Setting LIVE: poll 1 detik selama
     * resumed; apply ulang saat target/surface berubah (+ resume/
     * fokus/+3 detik sesudah resume agar log refresh: mendarat di
     * session.log sesudah redirect stderr native; log vc219 nol baris
     * refresh: karena apply onResume mendahului redirect).
     * Poll juga re-apply (maks sekali/3 detik) bila target >60 tetapi
     * Hz aktual mode sekarang jatuh di bawah vote terapan -0,5
     * (OEM reset/jatuh 60 sesudah freeze, log vc219: panel sempat
     * 120 Hz di base120 lalu 60 Hz di base90) -- tanpa ini vote yang
     * sudah terpasang tidak pernah dipasang ulang karena target dan
     * surface tidak berubah. */
    private Handler refreshHandler;
    private SettingsStore refreshStore;
    private int refreshAppliedTarget = -1;
    private Surface refreshAppliedSurface;
    private float refreshAppliedVoteHz;   // vote Hz terapan terakhir (0 = dibersihkan)
    private float refreshExpectedHz;      // Hz aktual yang diharapkan dari vote (0 = tak ada/tak terjangkau resolusi-sama)
    private long refreshLastApplyMs;      // elapsedRealtime apply terakhir: rate-limit re-apply poll
    private int refreshGeneration;
    private final Runnable refreshPoll = new Runnable() {
        @Override public void run() {
            applyRefreshVote(false);
            if (refreshHandler != null) refreshHandler.postDelayed(this, 1000);
        }
    };

    private void startRefreshVotePoll() {
        if (refreshHandler == null) refreshHandler = new Handler(Looper.getMainLooper());
        refreshHandler.removeCallbacks(refreshPoll);
        applyRefreshVote(true);
        /* ulangi sekali sesudah native redirect stderr: log vc219 nol
         * baris refresh: karena apply onResume mendahului redirect */
        refreshHandler.postDelayed(() -> applyRefreshVote(true), 3000);
        refreshHandler.postDelayed(refreshPoll, 1000);
    }

    private void stopRefreshVotePoll() {
        if (refreshHandler != null) refreshHandler.removeCallbacks(refreshPoll);
    }

    private static void refreshSay(String text) {
        Log.i(TAG, "refresh: " + text);
        byte[] b = ("    refresh: " + text + "\n").getBytes(StandardCharsets.UTF_8);
        try { Os.write(FileDescriptor.err, b, 0, b.length); }
        catch (Exception ignored) { }   // session.log
    }

    private static int snapFrameRate(int v) {
        return v >= 120 ? 120 : v >= 90 ? 90 : v >= 60 ? 60 : v >= 45 ? 45 : 30;
    }

    /* Target output yang benar-benar disubmit window loop: frame_rate
     * native, atau target framegen bila pasangan sah (frame_rates.h:
     * 30->45/60, 45->90, 60->120; legacy 1 = 200 hanya di base 30). */
    private int refreshOutputTarget() {
        if (refreshStore == null) refreshStore = new SettingsStore(this);
        int base = snapFrameRate(refreshStore.getInt("frame_rate", 30));
        int mult = refreshStore.getInt("framegen", 0);
        if (mult == 1) mult = base == 30 ? 200 : 0;
        boolean valid = (base == 30 && (mult == 150 || mult == 200))
                || ((base == 45 || base == 60) && mult == 200);
        int fgTarget = valid ? base * mult / 100 : 0;
        return Math.max(base, fgTarget);
    }

    private Display gameDisplay() {
        try {
            if (Build.VERSION.SDK_INT >= 30) return getDisplay();
            WindowManager wm = (WindowManager) getSystemService(WINDOW_SERVICE);
            return wm != null ? wm.getDefaultDisplay() : null;
        } catch (Exception e) { return null; }
    }

    /** Hz aktual mode layar sekarang (0 = tak diketahui). Dipanggil
     *  native (window.c panel_refresh_hz, cache 500 ms): mode SDL basi
     *  (refresh saat surface dibuat, sebelum vote), jadi log pacing /
     *  overlay harus membaca ini agar tidak terus bilang 60 Hz. */
    public float displayRefreshHz() {
        try {
            Display d = gameDisplay();
            if (d == null) return 0f;
            Display.Mode m = d.getMode();
            return m != null ? m.getRefreshRate() : d.getRefreshRate();
        } catch (Exception e) { return 0f; }
    }

    private Surface gameSurface() {
        try {
            if (mSurface == null || mSurface.getHolder() == null) return null;
            Surface s = mSurface.getHolder().getSurface();
            return s != null && s.isValid() ? s : null;
        } catch (Exception e) { return null; }
    }

    private void applyRefreshVote(boolean force) {
        try {
            int target = refreshOutputTarget();
            Surface surface = gameSurface();
            boolean reapply = false;
            float reapplyActual = 0f;
            if (!force && target == refreshAppliedTarget && surface == refreshAppliedSurface) {
                /* Target/surface sama: diam, kecuali vote >60 sudah
                 * terpasang tetapi Hz aktual jatuh di bawahnya (OEM
                 * reset/jatuh 60 sesudah freeze) -- pasang ulang,
                 * maks sekali per 3 detik supaya switch mode async
                 * yang sedang jalan tidak diulang tiap poll (flicker).
                 * Target <=60 / vote tak terjangkau: selalu diam. */
                if (target <= 60 || refreshExpectedHz <= 0f) return;
                Display d0 = gameDisplay();
                if (d0 == null) return;
                Display.Mode m0 = d0.getMode();
                float actual = m0 != null ? m0.getRefreshRate() : d0.getRefreshRate();
                if (actual >= refreshExpectedHz - 0.5f) return;
                if (SystemClock.elapsedRealtime() - refreshLastApplyMs < 3000) return;
                reapply = true;
                reapplyActual = actual;
            }
            Display display = gameDisplay();
            Window window = getWindow();
            if (display == null || window == null) return;   // poll berikutnya coba lagi
            Display.Mode current = display.getMode();
            Display.Mode[] modes = display.getSupportedModes();
            StringBuilder list = new StringBuilder();
            float panelMax = 0f;
            if (modes != null) for (Display.Mode m : modes) {
                if (list.length() > 0) list.append(' ');
                list.append(m.getModeId()).append(':')
                    .append(m.getPhysicalWidth()).append('x').append(m.getPhysicalHeight())
                    .append('@').append(String.format(Locale.US, "%.1f", m.getRefreshRate()));
                if (m.getRefreshRate() > panelMax) panelMax = m.getRefreshRate();
            }
            float actualBefore = current != null ? current.getRefreshRate() : display.getRefreshRate();
            WindowManager.LayoutParams lp = window.getAttributes();
            if (target <= 60) {
                /* Hemat seperti sebelumnya: tidak ada vote sama sekali. */
                lp.preferredDisplayModeId = 0;
                lp.preferredRefreshRate = 0f;
                window.setAttributes(lp);
                if (surface != null && Build.VERSION.SDK_INT >= 30)
                    surface.setFrameRate(0f, Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
                refreshAppliedVoteHz = 0f;
                refreshExpectedHz = 0f;
                refreshSay("target " + target + " FPS <=60: vote dibersihkan (hemat, perilaku lama)"
                        + ", panel maks " + String.format(Locale.US, "%.1f", panelMax)
                        + " Hz, aktual " + String.format(Locale.US, "%.1f", actualBefore)
                        + " Hz, modes [" + list + "]");
            } else {
                /* Mode resolusi-sama (rotasi tertukar tetap sama) terkecil
                 * yang >= target; tidak ada -> tertinggi resolusi-sama
                 * (panel 60 Hz: tetap 60 unik, jujur di log). Resolusi
                 * tidak pernah diganti: swapchain/Hor+ tidak boleh pecah. */
                Display.Mode chosen = null, highestSameRes = null;
                if (modes != null && current != null) for (Display.Mode m : modes) {
                    boolean sameRes = (m.getPhysicalWidth() == current.getPhysicalWidth()
                                    && m.getPhysicalHeight() == current.getPhysicalHeight())
                            || (m.getPhysicalWidth() == current.getPhysicalHeight()
                                    && m.getPhysicalHeight() == current.getPhysicalWidth());
                    if (!sameRes) continue;
                    if (highestSameRes == null || m.getRefreshRate() > highestSameRes.getRefreshRate())
                        highestSameRes = m;
                    if (m.getRefreshRate() >= target - 0.5f
                            && (chosen == null || m.getRefreshRate() < chosen.getRefreshRate()))
                        chosen = m;
                }
                if (chosen == null) chosen = highestSameRes;
                /* Vote Hz: target persis bila mode/alternatif seamless-nya
                 * memuat target; bila mode terpilih di atas target tanpa
                 * alternatif target (mis. target 90, mode 60/120 saja),
                 * vote Hz mode itu -- vote 90 fixed-source bisa membuat
                 * SurfaceFlinger turun ke alternatif 60. */
                float voteHz = target;
                if (chosen != null) {
                    boolean hasTarget = Math.abs(chosen.getRefreshRate() - target) < 0.5f;
                    if (!hasTarget && Build.VERSION.SDK_INT >= 31) {
                        float[] alt = chosen.getAlternativeRefreshRates();
                        if (alt != null) for (float a : alt)
                            if (Math.abs(a - target) < 0.5f) hasTarget = true;
                    }
                    if (!hasTarget) voteHz = chosen.getRefreshRate();
                    lp.preferredDisplayModeId = chosen.getModeId();
                }
                lp.preferredRefreshRate = voteHz;
                window.setAttributes(lp);
                if (surface != null && Build.VERSION.SDK_INT >= 31)
                    surface.setFrameRate(voteHz, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE,
                            Surface.CHANGE_FRAME_RATE_ALWAYS);
                else if (surface != null && Build.VERSION.SDK_INT >= 30)
                    surface.setFrameRate(voteHz, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE);
                refreshAppliedVoteHz = voteHz;
                refreshExpectedHz = chosen != null ? voteHz : 0f;
                refreshSay("target " + target + " FPS >60: minta mode "
                        + (chosen != null ? chosen.getModeId() + " ("
                            + chosen.getPhysicalWidth() + "x" + chosen.getPhysicalHeight()
                            + "@" + String.format(Locale.US, "%.1f", chosen.getRefreshRate()) + " Hz)"
                            : "tidak ada resolusi-sama")
                        + ", vote " + String.format(Locale.US, "%.1f", voteHz) + " Hz"
                        + ", panel maks " + String.format(Locale.US, "%.1f", panelMax)
                        + " Hz, aktual sebelum " + String.format(Locale.US, "%.1f", actualBefore)
                        + " Hz, modes [" + list + "]"
                        + (panelMax < target - 0.5f
                            ? " -- panel di bawah target: frame unik maks Hz panel" : "")
                        + (reapply
                            ? " -- re-apply: aktual " + String.format(Locale.US, "%.1f", reapplyActual)
                                + " Hz < vote " + String.format(Locale.US, "%.1f", voteHz)
                                + " Hz (target " + target + " FPS, OEM reset/jatuh?)"
                            : ""));
            }
            refreshAppliedTarget = target;
            refreshAppliedSurface = surface;
            refreshLastApplyMs = SystemClock.elapsedRealtime();
            final int generation = ++refreshGeneration;
            final int appliedTarget = target;
            Handler h = refreshHandler != null ? refreshHandler
                    : new Handler(Looper.getMainLooper());
            for (long delay : new long[] {800, 2500}) {
                h.postDelayed(() -> {
                    if (generation != refreshGeneration) return;
                    try {
                        Display d = gameDisplay();
                        Display.Mode m = d != null ? d.getMode() : null;
                        refreshSay("aktual " + (m != null
                                ? m.getModeId() + " " + m.getPhysicalWidth() + "x"
                                    + m.getPhysicalHeight() + "@"
                                    + String.format(Locale.US, "%.1f", m.getRefreshRate()) + " Hz"
                                : "tak diketahui")
                                + " (target " + appliedTarget + " FPS, sesudah vote)");
                    } catch (Exception ignored) { }
                }, delay);
            }
        } catch (Exception e) {
            refreshSay("vote gagal: " + e);
        }
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        // Vulkan loader and driver globals are scoped to :game. Restart that process for the next Play.
        if (isFinishing()) android.os.Process.killProcess(android.os.Process.myPid());
    }

    @Override
    protected String[] getArguments() { return args.toArray(new String[0]); }

    private static String read(InputStream in) throws Exception {
        StringBuilder s = new StringBuilder();
        try (BufferedReader r = new BufferedReader(new InputStreamReader(in, StandardCharsets.UTF_8))) {
            for (String l; (l = r.readLine()) != null; ) s.append(l).append('\n');
        }
        return s.toString();
    }

    private void prepare() throws Exception {
        AssetManager am = getAssets();
        File files = new File(getFilesDir(), "nativ");
        File ext = getExternalFilesDir(null);
        File data = ext != null ? ext : getFilesDir();
        new File(data, "fs").mkdirs();
        // the images once per APK: assets/nativ/stamp.txt names its build
        String stamp = read(am.open("nativ/stamp.txt"));
        File have = new File(files, "stamp.txt");
        if (!have.isFile() || !read(new java.io.FileInputStream(have)).equals(stamp)) {
            files.mkdirs();
            byte[] buf = new byte[1 << 20];
            for (String n : am.list("nativ")) {
                if (n.equals("stamp.txt")) continue;
                try (InputStream in = am.open("nativ/" + n); OutputStream out = new FileOutputStream(new File(files, n + ".part"))) {
                    for (int k; (k = in.read(buf)) > 0; ) out.write(buf, 0, k);
                }
                if (!new File(files, n + ".part").renameTo(new File(files, n))) throw new Exception("can't place " + n);
            }
            try (OutputStream out = new FileOutputStream(have)) { out.write(stamp.getBytes(StandardCharsets.UTF_8)); }
            Log.i(TAG, "the game's images copied to " + files);
        }
        /* v47: RECOMP_PRESENT_MODE launch.txt dilepas supaya row present_mode
         * in-game/launcher berlaku. Default tersimpan mailbox ditulis sekali
         * bila belum ada, supaya perilaku terbukti (mailbox+2) tidak berubah
         * diam-diam jadi vsync. */
        try {
            SettingsStore store = new SettingsStore(this);
            if (!store.has("present_mode")) store.set("present_mode", "mailbox");
        } catch (Exception e) { Log.w(TAG, "present_mode default tidak tertulis", e); }
        Os.setenv("NATIV_DATA", data.getAbsolutePath(), true);
        Os.setenv("SDL_ORIENTATIONS", "LandscapeLeft LandscapeRight", true);
        for (String l : read(am.open("nativ/launch.txt")).split("\n")) {
            String v = l.length() > 4 ? l.substring(4).replace("$FILES", files.getAbsolutePath()).replace("$DATA", data.getAbsolutePath()) : "";
            if (l.startsWith("arg ")) args.add(v);
            else if (l.startsWith("env ") && v.indexOf('=') > 0) Os.setenv(v.substring(0, v.indexOf('=')), v.substring(v.indexOf('=') + 1), true);
        }
        /* Preload FREE BATTLE: intent sekali jalan untuk proses
         * :game ini saja (proses dimatikan saat finish). Sesudah
         * loop launch.txt supaya tidak ditimpa env launch. MAIN
         * biasa meng-unset env-nya, jadi panel preload tidak
         * dibuka dan intent lama tidak bisa hidup lagi. */
        boolean freeBattleShortcut =
                getIntent().getBooleanExtra("senran_freebattle_shortcut", false);
        /* Token unik per ketuk FREE BATTLE. Token baru selalu
         * re-arm panel preload+auto boot walau proses :game
         * dipakai ulang; MAIN (env di-unset) tanpa panel/cover. */
        long freeBattleToken = freeBattleShortcut ? System.currentTimeMillis() : 0;
        /* Slot save default terbaru dari launcher; panel native
         * bisa menggantinya sampai Mulai (Continue ditahan),
         * native menjawab dialog load hanya slot terpilih. */
        int freeBattleSaveSlot = freeBattleShortcut
                ? getIntent().getIntExtra("senran_freebattle_save_slot", -1)
                : -1;
        if (freeBattleShortcut) {
            Os.setenv("RECOMP_SENRAN_FREEBATTLE_SHORTCUT",
                    String.valueOf(freeBattleToken), true);
            Os.setenv("RECOMP_SENRAN_FREEBATTLE_SAVE_SLOT",
                    String.valueOf(freeBattleSaveSlot), true);
        } else {
            unsetEnv("RECOMP_SENRAN_FREEBATTLE_SHORTCUT");
            unsetEnv("RECOMP_SENRAN_FREEBATTLE_SAVE_SLOT");
        }
        Log.i(TAG, "freebattle shortcut: intent=" + (freeBattleShortcut ? 1 : 0)
                + " token=" + freeBattleToken
                + " save-slot=" + freeBattleSaveSlot
                + " (1 = preload panel native sejak awal, boot di belakang, Continue ditahan sampai Mulai; 0 = MAIN biasa tanpa panel/cover)");
        // Render v13: pilihan Render di Pengaturan layar awal. RECOMP_RENDER_SCALE menang atas
        // skala resolusi in-game (settings render_scale), jadi pilihan ini menimpanya setiap Main
        // dan berlaku mulai Main ini. 2x Pintar: 3D 2x + efek/2D 1x (RECOMP_MIXED_2D=1 adalah
        // default awalnya; mode yang disimpan di dalam game, render_scale_mode, menang atasnya).
        // Ditaruh sesudah loop launch.txt supaya tidak ditimpa env launch.
        String render = getIntent().getStringExtra("senran_render");
        // Preset Maksimal v13: tidak memangkas apa pun. Render dipaksa 2x Penuh
        // (3D + efek + 2D/tulisan semua 2x, tanpa Pintar/dynamic), menimpa pilihan
        // Render untuk launch ini; sisa preset (post/aniso/shadow/framegen) di bawah.
        boolean maksimal = "maksimal".equals(getIntent().getStringExtra("senran_preset"));
        boolean vita3k = "vita3k".equals(getIntent().getStringExtra("senran_preset"));
        boolean renderPintar = !maksimal && !vita3k && "2x_pintar".equals(render);
        boolean renderPenuh = maksimal || vita3k || "2x_penuh".equals(render);
        boolean render15 = !maksimal && !vita3k && "1_5x".equals(render);
        String manualScale = "2_5x".equals(render) ? "2.5" : "3x".equals(render) ? "3"
                : "4x".equals(render) ? "4" : "5x".equals(render) ? "5" : "6x".equals(render) ? "6" : null;
        String scaleEnv = (renderPenuh || renderPintar) ? "2" : render15 ? "1.5"
                : (!maksimal && !vita3k && manualScale != null) ? manualScale : "1";
        /* v47 sinkron: skala tersimpan (in-game/launcher) menang; env hanya
         * default awal dari pref, kecuali preset Maksimal/Vita3K-like memaksa. */
        SettingsStore settingsStore = new SettingsStore(this);
        settingsStore.importRenderChoice(this);   /* migrasi resolusi utama lama 0,5x/0,75x -> 1x */
        settingsStore.migrateTextureBudgetV156(this);   /* migrasi v156 pensiun: default texture 256 semua perangkat, nilai tersimpan dihormati */
        if (maksimal || vita3k || !settingsStore.has("render_scale"))
            Os.setenv("RECOMP_RENDER_SCALE", scaleEnv, true);
        else unsetEnv("RECOMP_RENDER_SCALE");   // v81: env launch lama tidak boleh menang atas nilai tersimpan
        if (!settingsStore.has("render_scale_mode"))
            Os.setenv("RECOMP_MIXED_2D", renderPintar ? "1" : "0", true);
        else unsetEnv("RECOMP_MIXED_2D");
        Log.i(TAG, "render " + (renderPintar ? "2x Smart (3D 2x + efek 1x)"
                 : renderPenuh ? "2x Full" : render15 ? "1,5x (1440x816)" : manualScale != null ? manualScale + "x manual" : "1x")
                + (maksimal ? " (Preset Maksimal menimpa pilihan Render \"" + render + "\")" : "")
                + " (RECOMP_RENDER_SCALE=" + scaleEnv
                + ", RECOMP_MIXED_2D=" + (renderPintar ? "1" : "0")
                + "); menimpa skala in-game, berlaku mulai Main ini");
        // Layar v12: Fullscreen Hor+ opt-in dari Pengaturan layar awal. RECOMP_ASPECT=window
        // membuat k mengikuti layar (2400x1080 -> k 1,259); hook kamera pack melebarkan FOV,
        // HUD dipersempit 1/k, dan cap anamorphic gfx_gpu.c menjaga render tetap 960x544
        // di skala 1. Asli: env TIDAK diset, aspect_ratio native (k=1, hook no-op) berlaku.
        // Ditaruh sesudah loop launch.txt supaya tidak ditimpa env launch. Berlaku mulai
        // Main ini; kamera game dibaca saat konstruktor, jadi ganti opsi = Main berikutnya.
        // v78: settings.ini aspect_ratio is the single source (native|window|21:9),
        // synced launcher <-> in-game overlay; RECOMP_ASPECT env would override the
        // in-game choice, so always clear it. Fullscreen Hor+ = window (20:9 fills
        // 2400x1080, no bars/stretch/crop), 21:9 Hor+ = explicit, Asli = native.
        try { Os.unsetenv("RECOMP_ASPECT"); } catch (Exception ignored) {}
        Log.i(TAG, "layar " + getIntent().getStringExtra("senran_aspect")
                + " (aspect_ratio settings.ini, RECOMP_ASPECT dibersihkan)");
        // Shadow v9: default asli Vita (1 tap, seperti game/Vita3K). Soft shadow v1-v8
        // menjalankan ulang fragment program 16x (PCF) -- tersangka bug shadow + beban GPU Mali.
        // Shadow TIDAK dimatikan; opsi Lembut ada di Pengaturan layar awal.
        boolean softShadow = "lembut".equals(getIntent().getStringExtra("senran_shadow"));
        if (!settingsStore.has("shadow_filter"))
            Os.setenv("RECOMP_SHADOW_FILTER", softShadow ? "1" : "0", true);
        else unsetEnv("RECOMP_SHADOW_FILTER");
        Log.i(TAG, "shadow " + (softShadow ? "lembut PCF 16 tap" : "asli Vita 1 tap"));
        /* v112 Efek/Bayangan: migrasi sekali + env pemaksa preset.
         * effects_mode belum ada: effect_scale tersimpan <1 (pengguna
         * Lowest lama) -> Dikurangi, selain itu Penuh. Preset Lowest dan
         * shadow_mode belum ada -> Bayangan Mati sekali. Pilihan tersimpan
         * tidak pernah ditimpa; Maksimal/Vita3K-like memaksa Penuh/Asli
         * lewat env saja, preset lain membersihkan env sisa. */
        try {
            if (!settingsStore.has("effects_mode"))
                settingsStore.setInt("effects_mode",
                        settingsStore.getFloat("effect_scale", 1) < 1 ? 1 : 0);
            if ("lowest".equals(getIntent().getStringExtra("senran_preset"))
                    && !settingsStore.has("shadow_mode"))
                settingsStore.setInt("shadow_mode", 2);
            /* v116: pengguna Lowest lama yang belum punya sub3d_scale
             * mendapat default Lowest baru 0,75x sekali; sesudah itu
             * pilihan satu-satu (1x/0,75x/0,5x) persisten. */
            if ("lowest".equals(getIntent().getStringExtra("senran_preset"))
                    && !settingsStore.has("sub3d_scale"))
                settingsStore.setInt("sub3d_scale", 1);
        } catch (Exception e) { Log.w(TAG, "migrasi effects/shadow v112 gagal", e); }
        if (maksimal || vita3k) {
            Os.setenv("RECOMP_EFFECTS_MODE", "0", true);
            Os.setenv("RECOMP_SHADOW_MODE", "0", true);
            Os.setenv("RECOMP_SUB3D_SCALE", "0", true);   // v116: Maksimal tanpa pangkas, sub-1x mati
            Os.setenv("RECOMP_MOB_RES_PCT", "100", true);   // vc217: Maksimal/Vita3K-like resolusi mob penuh, slider tersimpan tidak ditimpa
        } else {
            unsetEnv("RECOMP_EFFECTS_MODE");
            unsetEnv("RECOMP_SHADOW_MODE");
            unsetEnv("RECOMP_SUB3D_SCALE");
            unsetEnv("RECOMP_MOB_RES_PCT");
        }
        Log.i(TAG, "effects_mode=" + settingsStore.get("effects_mode")
                + " shadow_mode=" + settingsStore.get("shadow_mode")
                + " sub3d_scale=" + settingsStore.get("sub3d_scale")
                + " mob_res_pct=" + settingsStore.mobResPct()
                + ((maksimal || vita3k) ? " (ditimpa preset: Efek Penuh + Bayangan Asli + Resolusi mob 100%)" : ""));
        // Preset Performa (opsional, kompromi kualitas): post dimatikan, render mengikuti pilihan Render.
        if ("performa".equals(getIntent().getStringExtra("senran_preset"))) {
            Os.setenv("RECOMP_POST_AA", "0", true);
            Os.setenv("RECOMP_SHARPEN", "0", true);
            Os.setenv("RECOMP_SHADOW_FILTER", "0", true);
            Log.i(TAG, "preset Performa: FXAA/sharpen/soft-shadow off, render mengikuti pilihan Render, effects_mode/shadow_mode mengikuti pilihan tersimpan");
        }
        // Preset Maksimal v13 (tanpa pangkas; render 2x Penuh sudah dipaksa di atas,
        // menimpa pilihan Render). Semua env di sini sesudah loop launch.txt, jadi
        // menang atas launch.txt (mis. RECOMP_ANISO=1) dan atas setting in-game yang
        // env-nya menang (post_aa, anisotropy, shadow_filter, framegen).
        //  - FXAA penuh (1), bukan FXAA Fast (2).
        //  - Sharpen 0.35 (default CAS; lebih tinggi bukan lebih bagus, halo).
        //    Catatan mekanisme existing: nilai "sharpen" tersimpan di menu in-game
        //    menang atas RECOMP_SHARPEN (post.c), sama seperti mode render tersimpan
        //    menang atas RECOMP_MIXED_2D -- dijelaskan di ringkasan preset Setup.
        //  - Aniso 16: tertinggi; aniso_want() di gfx_gpu.c meng-clamp ke 16 dan itu
        //    default desktop, jadi aman.
        //  - Shadow asli Vita 1 tap (0), menimpa pilihan Shadow Lembut: soft PCF
        //    16 tap pernah seam dan hanya sebagian varian shader yang kena, jadi
        //    bukan kualitas tertinggi yang benar; 1 tap sama seperti game/Vita3K.
        //  - Framegen mati (0): frame asli saja, menang atas setting framegen
        //    in-game untuk launch ini. Layar Hor+ tetap pilihan terpisah di atas.
        if (maksimal) {
            Os.setenv("RECOMP_POST_AA", "1", true);
            Os.setenv("RECOMP_SHARPEN", "0.35", true);
            Os.setenv("RECOMP_SHARPEN_FORCE", "1", true);
            Os.setenv("RECOMP_POST_FAST", "0", true);   // v84: Maksimal no-cuts, CAS resolusi layar penuh
            Os.setenv("RECOMP_ANISO", "16", true);
            Os.setenv("RECOMP_SHADOW_FILTER", "0", true);
            // v73: framegen mengikuti setting in-game, termasuk di 2x (default tetap mati)
            Log.i(TAG, "preset Maksimal (tanpa pangkas): render 2x Full (RECOMP_RENDER_SCALE=2,"
                    + " RECOMP_MIXED_2D=0, menimpa pilihan Render), FXAA penuh (RECOMP_POST_AA=1),"
                    + " sharpen 0.35, aniso 16x, Bayangan Asli + Efek Penuh dipaksa env (pilihan tersimpan tidak dihapus), Post cepat mati,"
                    + " framegen/Native 45/60/90/120 mengikuti setting (bisa digabung)"
                    + " (2x tidak direkomendasikan untuk Native 60/90/120; preset tidak menimpa frame rate);"
                    + " Layar Hor+ tetap pilihan terpisah");
        }
        // Preset Vita3K-like v16: meniru jalur terbukti Vita3K di log Nelliel (2x, texture
        // viewport/bilinear present tanpa FXAA/CAS, aniso 1, shadow asli, framegen mati).
        // Scene-path v16 (relaxed precision metadata, scene queue cap, async pipeline 3)
        // berlaku di semua preset termasuk Seimbang default; preset ini hanya menyamakan
        // present/post/render dengan Vita3K. Maksimal tetap no-cuts dan tidak diubah.
        if (vita3k) {
            Os.setenv("RECOMP_POST_AA", "0", true);
            Os.setenv("RECOMP_SHARPEN", "0", true);
            Os.setenv("RECOMP_ANISO", "1", true);
            Os.setenv("RECOMP_SHADOW_FILTER", "0", true);
            // v73: framegen mengikuti setting in-game, termasuk di 2x (default tetap mati)
            Log.i(TAG, "preset Vita3K-like: render 2x Full, present bilinear (FXAA/sharpen off), aniso 1, Bayangan Asli + Efek Penuh dipaksa env, framegen/Native 45/60/90/120 mengikuti setting (bisa digabung)");
        }
        /* Texture budget dibaca dari setting tersimpan tiap Main (bukan
         * dipaksa preset mana pun, termasuk Maksimal/Vita3K-like):
         * belum pernah tersimpan -> default katalog 256 MB di semua
         * perangkat; tersimpan 512 (atau nilai lain 160-512) tetap
         * dihormati. Nilai aktif diteruskan ke env dan dicatat di log
         * preset Lowest di bawah + log aktivasi native gfx_gpu.c.
         * Thread mode diteruskan ke thread_place.c. */
        int texBudget = settingsStore.getInt("texture_budget_mb", 256);   /* default 256 semua perangkat */
        if (texBudget < 160) texBudget = 160; if (texBudget > 512) texBudget = 512;
        Os.setenv("RECOMP_GPU_TEX_BUDGET_MB", Integer.toString(texBudget), true);
        int threadMode = settingsStore.getInt("thread_mode", 0); if (threadMode < 0 || threadMode > 3) threadMode = 0;   // v112: 3 = Dinamis penuh termasuk tepat 2 inti besar
        Os.setenv("RECOMP_THREAD_MODE", Integer.toString(threadMode), true);
        if ("lowest".equals(getIntent().getStringExtra("senran_preset"))) {
            /* Lowest bukan bundel env pemaksa: defaultnya sudah ditulis
             * sekali ke settings.ini saat dipilih (SettingsStore.applyLowest).
             * Di sini hanya pastikan env preset lain tidak membunuh pilihan
             * satu-satu -- terutama RECOMP_POST_AA=0 Performa/Vita3K-like
             * yang membuat FXAA Cepat Nelliel tidak aktif di Helio G80. */
            unsetEnv("RECOMP_POST_AA");
            unsetEnv("RECOMP_SHARPEN_FORCE");
            unsetEnv("RECOMP_POST_FAST");
            unsetEnv("RECOMP_ANISO");
            Log.i(TAG, "preset Lowest (paling ringan): setting satu-satu dari settings.ini"
                    + " (render " + settingsStore.get("render_scale")
                    + "x, effects_mode=" + settingsStore.get("effects_mode")
                    + ", shadow_mode=" + settingsStore.get("shadow_mode")
                    + ", sub3d_scale=" + settingsStore.get("sub3d_scale")
                    + ", effect_scale(legacy)=" + settingsStore.get("effect_scale")
                    + "x, lean_present=" + settingsStore.get("lean_present")
                    + ", post_aa=" + settingsStore.get("post_aa")
                    + " [2=FXAA Cepat], smart_enhance=" + settingsStore.get("smart_enhance")
                    + ", sharpen=" + settingsStore.get("sharpen")
                    + ", anisotropy=" + settingsStore.get("anisotropy")
                    + ", shadow_filter=" + settingsStore.get("shadow_filter")
                    + ", framegen=" + settingsStore.get("framegen")
                    + ", frame_rate=" + settingsStore.get("frame_rate") + " (Native 45/60/90/120 tidak diubah Lowest)"
                    + ", aspect_ratio=" + settingsStore.get("aspect_ratio")
                    + ", texture_budget_mb=" + texBudget
                    + ", thread_mode=" + threadMode + ")");
        } else if (!maksimal && !vita3k
                && !"performa".equals(getIntent().getStringExtra("senran_preset"))) {
            /* Seimbang: bersihkan sisa env pemaksa dari launch sebelumnya
             * di proses yang sama supaya setting tersimpan yang berlaku. */
            unsetEnv("RECOMP_POST_AA");
            unsetEnv("RECOMP_SHARPEN_FORCE");
            unsetEnv("RECOMP_POST_FAST");
            unsetEnv("RECOMP_ANISO");
        }
        // HUD performa gaya GameHub (default nyala, bisa dimatikan di Pengaturan layar awal).
        boolean hud = getIntent().getBooleanExtra("senran_hud", true);
        Os.setenv("RECOMP_OSD", hud ? "2" : "0", true);
        Os.setenv("RECOMP_HUD_GAMEHUB", hud ? "1" : "0", true);
        Log.i(TAG, "data folder " + data + ", " + args.size() + " arguments");
    }
}
