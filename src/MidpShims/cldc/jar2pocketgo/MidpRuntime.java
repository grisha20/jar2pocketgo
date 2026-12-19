package jar2pocketgo;

import org.teavm.interop.Address;
import javax.microedition.lcdui.Display;
import javax.microedition.lcdui.Displayable;
import javax.microedition.midlet.MIDlet;
import java.util.Hashtable;

public final class MidpRuntime {
    private static final Hashtable<String, String> appProps = new Hashtable<String, String>();
    private static MIDlet activeMidlet;
    private static volatile boolean running = false;
    private static volatile boolean nativeInitialized = false;
    private static volatile boolean dirty = true;
    private static int activeThreads = 1;
    private static final int[] keyPair = new int[2];
    private static Thread mainLoopThread;
    private static boolean inPump = false;
    private static long lastPumpMs = 0L;
    private static int timeCallsSincePump = 0;

    private MidpRuntime() {}

    public static void setAppProperty(String key, String value) {
        if (key != null && value != null) {
            appProps.put(key, value);
        }
    }

    public static String getAppProperty(String key) {
        return key != null ? appProps.get(key) : null;
    }

    public static void requestRepaint() {
        dirty = true;
    }

    public static void setActiveMidlet(MIDlet m) {
        activeMidlet = m;
    }

    public static MIDlet getActiveMidlet() {
        return activeMidlet;
    }

    public static void notifyDestroyed() {
        running = false;
        NativeBridge.cRequestQuit();
    }

    public static void registerThreadDelta(int delta) {
        activeThreads += delta;
        if (activeThreads < 1) activeThreads = 1;
    }

    private static void coopPumpAt(long nowMs) {
        if (nowMs - lastPumpMs >= 16L) {
            pumpOnce();
        } else {
            timeCallsSincePump = 0;
        }
    }

    public static long coopCurrentTimeMillis() {
        long now = System.currentTimeMillis();
        if (running && !inPump && ++timeCallsSincePump >= 16) {
            coopPumpAt(now);
        }
        return now;
    }

    public static void coopInputPoll() {
        if (running && !inPump && ++timeCallsSincePump >= 16) {
            coopPumpAt(System.currentTimeMillis());
        }
    }

    public static void serviceRepaintsNow() {
        if (!running) return;
        if (!inPump && (System.currentTimeMillis() - lastPumpMs >= 12L)) {
            pumpOnce();
        }
        Display d = Display.getDisplay(activeMidlet);
        Displayable cur = d != null ? d.getCurrent() : null;
        if (cur != null && dirty && !inPump) {
            dirty = false;
            cur.internalRender();
            NativeBridge.cPresent();
        }
    }

    public static void pumpOnce() {
        if (inPump) return;
        inPump = true;
        timeCallsSincePump = 0;
        lastPumpMs = System.currentTimeMillis();
        try {
            if (NativeBridge.cTick() == 0) {
                running = false;
                if (Thread.currentThread() != mainLoopThread) {
                    try {
                        if (activeMidlet != null) activeMidlet.internalDestroyApp(true);
                    } catch (Throwable ignored) {}
                    NativeBridge.cShutdown();
                }
                return;
            }
            Display d = Display.getDisplay(activeMidlet);
            if (d != null) {
                Displayable cur = d.getCurrent();
                while (NativeBridge.cInputPoll(Address.ofData(keyPair)) != 0) {
                    if (cur != null) {
                        if (keyPair[1] == 2) cur.internalKeyRepeated(keyPair[0]);
                        else cur.internalKeyEvent(keyPair[0], keyPair[1] != 0);
                    }
                }
                d.internalPumpSerially();
                cur = d.getCurrent();
                if (cur != null && dirty) {
                    dirty = false;
                    cur.internalRender();
                    NativeBridge.cPresent();
                }
            }
            Runtime rt = Runtime.getRuntime();
            int total = (int) rt.totalMemory();
            int used = total - (int) rt.freeMemory();
            NativeBridge.cReportHeap(used, total, activeThreads);
        } finally {
            inPump = false;
            lastPumpMs = System.currentTimeMillis();
        }
    }

    public static boolean initNative(String title, int width, int height, int scaleMode,
                                     int softkeys, int audio, int midi, int debugHud) {
        if (nativeInitialized) return true;
        byte[] t = NativeBridge.toUtf8(title != null ? title : "jar2pocketgo");
        if (NativeBridge.cInit(Address.ofData(t), t.length, width, height,
                               scaleMode, softkeys, audio, midi, debugHud) == 0) {
            return false;
        }
        if (NativeBridge.cVirtWidth() < 0) {
            throw new ArithmeticException();
        }
        nativeInitialized = true;
        return true;
    }

    public static void runMainLoop(String title, int width, int height, int scaleMode,
                                   int softkeys, int audio, int midi, int debugHud,
                                   MIDlet midlet) {
        if (!initNative(title, width, height, scaleMode, softkeys, audio, midi, debugHud)) {
            return;
        }
        mainLoopThread = Thread.currentThread();
        activeMidlet = midlet;
        running = true;
        dirty = true;
        lastPumpMs = System.currentTimeMillis();

        try {
            NativeBridge.logOnce(10, "step: before startApp");
            midlet.internalStartApp();
            NativeBridge.logOnce(11, "step: after startApp");
        } catch (Throwable ex) {
            NativeBridge.logOnce(1, "MIDlet.startApp threw exception: " + ex.getClass().getName() + ": " + ex.getMessage());
        }

        while (running) {
            long frameStart = System.currentTimeMillis();
            NativeBridge.logOnce(12, "step: before pumpOnce");
            pumpOnce();
            NativeBridge.logOnce(13, "step: after pumpOnce");
            if (!running) break;
            long elapsed = System.currentTimeMillis() - frameStart;
            long remain = 16L - elapsed;
            if (remain > 0L) {
                try {
                    Thread.sleep(remain);
                    NativeBridge.logOnce(14, "step: after sleep16");
                } catch (InterruptedException ignored) {
                    break;
                }
            } else {
                Thread.yield();
                NativeBridge.logOnce(14, "step: after sleep16");
            }
        }

        try {
            midlet.internalDestroyApp(true);
        } catch (Throwable ignored) {}
        NativeBridge.cShutdown();
    }
}
