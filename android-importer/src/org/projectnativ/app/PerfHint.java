package org.projectnativ.app;

import android.content.Context;
import android.os.PerformanceHintManager;
import android.os.SystemClock;
import android.system.Os;
import android.util.Log;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileReader;
import java.nio.ByteBuffer;
import java.util.Arrays;

/**
 * Android Performance Hint API (ADPF) v2, Android 12+ only. NativActivity
 * checks SDK_INT >= 31 before constructing this class, so Android 11 (G85)
 * never touches it.
 *
 * The C runtime calls frame() once per presented guest frame
 * (sceDisplaySetFrameBuf in display.c). Unlike v1's 100 ms schedstat
 * estimator -- which scaled CPU time as if the target rate had already
 * happened and could report below target while deadlines were missed -- a
 * late frame here reports its measured wall duration, so Android learns the
 * game is behind. An on-time frame reports only the busiest frame-chain
 * thread's CPU time, not the vsync/pacing wait.
 *
 * vc240: the hint session also carries the frame producer threads (guest
 * main + the CThread job workers), not only aq_worker/GpuFunc/CpuFunc.
 * Their host TIDs come from the kernel registry (kernel.c records the
 * actual host thread that runs guest main / each CThread guest thread at
 * birth and removes it at exit), passed as "main:tid,CThread:tid,..."
 * whenever the set changes -- never guessed from comm names, since fibers
 * named CThread exist too and their strands churn. The session is
 * recreated whenever the merged thread set changes.
 *
 * DEFAULT ON on Android 12+ (Nelliel vc217): no saved adpf value means on;
 * the settings toggle can still save adpf=0, and env RECOMP_ADPF=0 in
 * launch.txt always wins (restart after changing). The display.c gate uses
 * the same rule, so while off
 * per-frame JNI call costs nothing while off. Target follows frame_rate
 * (30/45/60/90/120), re-read on scan; late is >105% of target, reported work is
 * capped at 3x target, and frames over 4x target (pause/loading) are
 * skipped instead of pinning clocks.
 */
final class PerfHint {
    private static final int MAX_THREADS = 12;   // aq+Gpu+Cpu+main+CThread xN
    private static final String[] COMM_ROLES = {"aq_worker", "GpuFunc", "CpuFunc"};

    private final Context context;
    private final SettingsStore settings;
    private final int[] tids = new int[MAX_THREADS];
    private final String[] roles = new String[MAX_THREADS];
    private final long[] last = new long[MAX_THREADS];
    private final FileInputStream[] sched = new FileInputStream[MAX_THREADS];
    private final ByteBuffer buf = ByteBuffer.allocate(64);
    private int threadCount;
    private int[] producerTids = new int[0];
    private String[] producerRoles = new String[0];
    private boolean producerDirty;
    private int[] sessionTids;
    private PerformanceHintManager.Session session;
    private StringBuilder pendingLog;
    private boolean active, broken, announced, announcedNoThreads, announcedReport,
            announcedReportFailure;
    private long lastTime, frames, reports, late, targetNs = targetNs(30);

    PerfHint(Context context) {
        this.context = context;
        this.settings = new SettingsStore(context);
    }

    static long targetNs(int frameRate) {
        int fps = frameRate >= 120 ? 120 : frameRate >= 90 ? 90
                : frameRate >= 60 ? 60 : frameRate >= 45 ? 45 : 30;   /* snap ke bawah 30/45/60/90/120 */
        return 1_000_000_000L / fps;
    }

    static boolean enabled(String env, int setting) {
        if ("0".equals(env)) return false;
        if ("1".equals(env)) return true;
        return setting != 0;   // caller default is 1: auto-on, saved 0 still wins
    }

    private boolean enabled() {
        return enabled(Os.getenv("RECOMP_ADPF"), settings.getInt("adpf", 1));
    }

    static int threadIndex(String name) {
        if (name == null) return -1;
        if (name.equals("aq_worker")) return 0;
        if (name.startsWith("OS_Thread [GpuF")) return 1;
        if (name.startsWith("OS_Thread [CpuF")) return 2;
        return -1;
    }

    /** Work to report for one frame; 0 means do not report. */
    static long frameWorkNs(long tookNs, long busiestCpuNs, long targetNs) {
        if (tookNs <= 0 || targetNs <= 0 || tookNs > targetNs * 4) return 0;
        if (tookNs > targetNs * 105 / 100)      // late: measured wall duration
            return Math.min(tookNs, targetNs * 3);
        if (busiestCpuNs <= 0) return 0;        // on time: CPU work only
        return Math.min(busiestCpuNs, tookNs);
    }

    /* Why the gate is on/off, named for the log: a saved adpf=0 from
     * the vc216 default-off era must not look like auto-ON failing. */
    private String gateReason() {
        String env = Os.getenv("RECOMP_ADPF");
        if ("0".equals(env)) return "off (env RECOMP_ADPF=0)";
        if ("1".equals(env)) return "on (env RECOMP_ADPF=1)";
        if (!settings.has("adpf")) return "on (auto Android 12+, no saved adpf value)";
        return settings.getInt("adpf", 1) != 0
                ? "on (saved adpf=1)"
                : "off (saved adpf=0; toggle ADPF on in settings, applies next Play)";
    }

    synchronized void start() {
        lastTime = 0;
        active = enabled();
        /* No say() here: onResume can run before native main redirects
         * stderr to session.log, which is how the vc217 T612 log lost
         * every adpf: line. The first frame() call announces instead;
         * if the gate is off the native side logs its own gate line. */
    }

    synchronized void stop() {
        active = false;
        lastTime = 0;
        closeSession();
    }

    /** Called from native code once per presented guest frame.
     * producers is "main:tid,CThread:tid,..." when the kernel producer
     * registry changed, else null. Returns queued adpf: event lines for
     * native code to write to stderr/session.log, or null when there is
     * nothing to log. Java FileDescriptor.err does not reach the file
     * native freopen()s as session.log (vc240 log lost every Java adpf:
     * line), while a direct Java append could be overwritten by the
     * native FILE offset; returning the lines keeps one writer. */
    synchronized String frame(String producers) {
        if (producers != null) parseProducers(producers);
        if (!announced) {
            announced = true;
            say(gateReason() + (active
                    ? ", waiting for frame threads (aq_worker/GpuFunc/CpuFunc + producer main/CThread)"
                    : ", native gate called anyway"));
        }
        if (!active || broken) return drainLog();
        try {
            long f = frames++;
            if (producerDirty || f % 150 == 0 || (session == null && f % 30 == 0)) {
                scan();
                producerDirty = false;
            }
            sample();
        } catch (Throwable e) {   // a hint must never take the game down
            broken = true;
            say("off: " + e);
            closeSession();
        }
        return drainLog();
    }

    private void parseProducers(String producers) {
        int[] tids = new int[MAX_THREADS];
        String[] roles = new String[MAX_THREADS];
        int n = 0;
        for (String part : producers.split(",")) {
            int colon = part.lastIndexOf(':');
            if (colon <= 0 || n >= MAX_THREADS) continue;
            try {
                int tid = Integer.parseInt(part.substring(colon + 1).trim());
                if (tid <= 0) continue;
                tids[n] = tid;
                roles[n] = part.substring(0, colon).trim();
                n++;
            } catch (NumberFormatException ignored) { }
        }
        producerTids = Arrays.copyOf(tids, n);
        producerRoles = Arrays.copyOf(roles, n);
        producerDirty = true;
    }

    private static String line(String path) {
        try (BufferedReader r = new BufferedReader(new FileReader(path))) {
            return r.readLine();
        } catch (Exception e) {
            return null;
        }
    }

    private void scan() {
        if (!enabled()) {
            active = false;
            say(gateReason());
            closeSession();
            return;
        }
        long wanted = targetNs(settings.getInt("frame_rate", 30));
        if (wanted != targetNs) {
            targetNs = wanted;
            lastTime = 0;
            if (session != null) {
                session.updateTargetWorkDuration(targetNs);
                say("target " + (targetNs / 1_000_000L) + " ms");
            }
        }
        int[] found = new int[3];
        String[] list = new File("/proc/self/task").list();
        if (list == null) return;
        for (String s : list) {
            String name = line("/proc/self/task/" + s + "/comm");
            int i = threadIndex(name == null ? null : name.trim());
            if (i >= 0) {
                try { found[i] = Integer.parseInt(s); }
                catch (NumberFormatException ignored) { }
            }
        }
        /* Merged desired set: comm-found frame chain first, then the
         * kernel-registered producers; a TID appears once. */
        int[] wantTids = new int[MAX_THREADS];
        String[] wantRoles = new String[MAX_THREADS];
        int want = 0;
        for (int i = 0; i < 3; i++)
            want = addThread(wantTids, wantRoles, want, found[i], COMM_ROLES[i]);
        for (int i = 0; i < producerTids.length; i++)
            want = addThread(wantTids, wantRoles, want, producerTids[i], producerRoles[i]);
        if (want == 0) {
            if (session != null) say("session closed (frame threads gone)");
            else if (!announcedNoThreads) {
                announcedNoThreads = true;
                say("on but no frame threads found yet (aq_worker/GpuFunc/CpuFunc comm names, producer registry empty); rescanning");
            }
            closeSession();
            threadCount = 0;
            return;
        }
        announcedNoThreads = false;
        if (want == threadCount
                && Arrays.equals(Arrays.copyOf(tids, want), Arrays.copyOf(wantTids, want))
                && Arrays.equals(Arrays.copyOf(roles, want), Arrays.copyOf(wantRoles, want))
                && Arrays.equals(sessionTids, Arrays.copyOf(wantTids, want)))   /* attempted set; a null session is not retried until the set changes or stop() */
            return;
        for (int i = 0; i < MAX_THREADS; i++) {
            closeSched(i);
            tids[i] = i < want ? wantTids[i] : 0;
            roles[i] = i < want ? wantRoles[i] : null;
            last[i] = 0;
            if (tids[i] != 0) {
                try {
                    sched[i] = new FileInputStream(
                            "/proc/self/task/" + tids[i] + "/schedstat");
                } catch (Exception ignored) { sched[i] = null; }
            }
        }
        threadCount = want;
        closeSession();
        sessionTids = Arrays.copyOf(tids, want);
        PerformanceHintManager m =
                context.getSystemService(PerformanceHintManager.class);
        session = m == null ? null : m.createHintSession(sessionTids, targetNs);
        announcedReport = false;
        boolean producer = false;
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < want; i++) {
            if (i > 0) sb.append(", ");
            sb.append(roles[i]).append(':').append(tids[i]);
            if ("main".equals(roles[i]) || "CThread".equals(roles[i])) producer = true;
        }
        say(session == null ? "not supported on this phone (createHintSession returned null: OEM/Android refused the hint session)"
                : "session threads=" + want + " roles=[" + sb + "] producer included="
                        + (producer ? "yes" : "no") + " target "
                        + (targetNs / 1_000_000L) + " ms");
    }

    private static int addThread(int[] tids, String[] roles, int n, int tid, String role) {
        if (tid <= 0 || n >= MAX_THREADS) return n;
        for (int i = 0; i < n; i++) if (tids[i] == tid) return n;
        tids[n] = tid;
        roles[n] = role;
        return n + 1;
    }

    /** First schedstat field (ns on CPU) via the cached fd; -1 on failure. */
    private long cpuNs(int i) {
        FileInputStream in = sched[i];
        if (in == null) return -1;
        try {
            buf.clear();
            int n = in.getChannel().read(buf, 0);
            if (n <= 0) return -1;
            long v = 0;
            for (int k = 0; k < n; k++) {
                byte b = buf.get(k);
                if (b < '0' || b > '9') break;
                v = v * 10 + (b - '0');
            }
            return v;
        } catch (Exception e) {
            closeSched(i);
            return -1;
        }
    }

    private void sample() {
        long now = SystemClock.elapsedRealtimeNanos();
        long busiest = 0;
        for (int i = 0; i < threadCount; i++) {
            if (tids[i] == 0) continue;
            long ran = cpuNs(i);
            if (ran < 0) continue;
            if (last[i] != 0 && ran >= last[i])
                busiest = Math.max(busiest, ran - last[i]);
            last[i] = ran;
        }
        long took = now - lastTime;
        boolean valid = lastTime != 0;
        lastTime = now;
        if (session == null || !valid) return;
        long work = frameWorkNs(took, busiest, targetNs);
        if (work == 0) return;
        try {
            session.reportActualWorkDuration(work);
        } catch (Throwable e) {   // first failure only; hint off, as before
            if (!announcedReportFailure) {
                announcedReportFailure = true;
                say("reportWorkDuration failed (first failure), off: " + e);
            }
            broken = true;
            closeSession();
            return;
        }
        if (!announcedReport) {
            announcedReport = true;
            say("reportWorkDuration active (first report work="
                    + (work / 1_000_000L) + " ms, threads=" + threadCount + ")");
        }
        if (took > targetNs * 105 / 100) late++;
        if (++reports % 300 == 0) late = 0;   /* counters only: no periodic log spam */
    }

    private void closeSched(int i) {
        if (sched[i] != null) {
            try { sched[i].close(); } catch (Exception ignored) { }
            sched[i] = null;
        }
    }

    private void closeSession() {
        if (session != null) session.close();
        session = null;
        sessionTids = null;
    }

    /* Event lines only (gate, session create/recreate on thread-set
     * change, producer included, first report active/failed, off):
     * queued for frame() to return to native, which writes them to
     * stderr/session.log -- the log Kirim log sends. */
    private void say(String text) {
        Log.i("Nativ", "adpf: " + text);
        if (pendingLog == null) pendingLog = new StringBuilder();
        pendingLog.append("    adpf: ").append(text).append('\n');
    }

    private String drainLog() {
        if (pendingLog == null || pendingLog.length() == 0) return null;
        String out = pendingLog.toString();
        pendingLog.setLength(0);
        return out;
    }
}
