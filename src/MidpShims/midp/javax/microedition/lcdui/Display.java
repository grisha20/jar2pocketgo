package javax.microedition.lcdui;

import jar2pocketgo.MidpRuntime;
import javax.microedition.midlet.MIDlet;
import java.util.Vector;

public class Display {
    private static Display instance;
    private Displayable current;
    private final Vector<Runnable> serialQueue = new Vector<Runnable>();

    private Display() {}

    public static Display getDisplay(MIDlet m) {
        if (instance == null) {
            instance = new Display();
        }
        return instance;
    }

    public Displayable getCurrent() {
        return current;
    }

    public void setCurrent(Displayable nextDisplayable) {
        if (current == nextDisplayable) {
            MidpRuntime.requestRepaint();
            return;
        }
        if (current != null) {
            current.internalShowNotify(false);
        }
        current = nextDisplayable;
        if (current != null) {
            current.internalShowNotify(true);
        }
        MidpRuntime.requestRepaint();
    }

    public void setCurrent(Alert alert, Displayable nextDisplayable) {
        if (alert != null) {
            alert.internalSetNext(this, nextDisplayable);
            setCurrent(alert);
        } else {
            setCurrent(nextDisplayable);
        }
    }

    public void setCurrentItem(Item item) {
        MidpRuntime.requestRepaint();
    }

    public void callSerially(Runnable r) {
        if (r != null) {
            synchronized (serialQueue) {
                serialQueue.addElement(r);
            }
        }
    }

    public void internalPumpSerially() {
        int count;
        synchronized (serialQueue) {
            count = serialQueue.size();
        }
        for (int i = 0; i < count; i++) {
            Runnable r = null;
            synchronized (serialQueue) {
                if (!serialQueue.isEmpty()) {
                    r = serialQueue.elementAt(0);
                    serialQueue.removeElementAt(0);
                }
            }
            if (r == null) break;
            try { r.run(); } catch (Throwable ignored) {}
        }
    }

    public boolean isColor() { return true; }
    public int numColors() { return 65536; }
    public int numAlphaLevels() { return 256; }
    public boolean flashBacklight(int duration) { return false; }
    public boolean vibrate(int duration) { return false; }

    public int getBestImageWidth(int imageType) { return 32; }
    public int getBestImageHeight(int imageType) { return 32; }

    public int getBorderStyle(boolean highlighted) { return Graphics.SOLID; }
    public int getColor(int colorSpecifier) {
        switch (colorSpecifier) {
            case 0: return 0x182028; /* COLOR_BACKGROUND */
            case 1: return 0xF0F4F8; /* COLOR_FOREGROUND */
            case 2: return 0x2060B0; /* COLOR_HIGHLIGHTED_BACKGROUND */
            case 3: return 0xFFFFFF; /* COLOR_HIGHLIGHTED_FOREGROUND */
            case 4: return 0x506070; /* COLOR_BORDER */
            case 5: return 0x60A0F0; /* COLOR_HIGHLIGHTED_BORDER */
            default: return 0xFFFFFF;
        }
    }
    public static final int LIST_ELEMENT = 1;
    public static final int CHOICE_GROUP_ELEMENT = 2;
    public static final int ALERT = 3;
    public static final int COLOR_BACKGROUND = 0;
    public static final int COLOR_FOREGROUND = 1;
    public static final int COLOR_HIGHLIGHTED_BACKGROUND = 2;
    public static final int COLOR_HIGHLIGHTED_FOREGROUND = 3;
    public static final int COLOR_BORDER = 4;
    public static final int COLOR_HIGHLIGHTED_BORDER = 5;
}
