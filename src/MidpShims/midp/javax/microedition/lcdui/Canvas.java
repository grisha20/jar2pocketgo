package javax.microedition.lcdui;

import jar2pocketgo.MidpRuntime;
import jar2pocketgo.NativeBridge;

public abstract class Canvas extends Displayable {
    public static final int UP     = 1;
    public static final int LEFT   = 2;
    public static final int RIGHT  = 5;
    public static final int DOWN   = 6;
    public static final int FIRE   = 8;
    public static final int GAME_A = 9;
    public static final int GAME_B = 10;
    public static final int GAME_C = 11;
    public static final int GAME_D = 12;

    public static final int KEY_NUM0  = 48;
    public static final int KEY_NUM1  = 49;
    public static final int KEY_NUM2  = 50;
    public static final int KEY_NUM3  = 51;
    public static final int KEY_NUM4  = 52;
    public static final int KEY_NUM5  = 53;
    public static final int KEY_NUM6  = 54;
    public static final int KEY_NUM7  = 55;
    public static final int KEY_NUM8  = 56;
    public static final int KEY_NUM9  = 57;
    public static final int KEY_STAR  = 42;
    public static final int KEY_POUND = 35;

    private final Graphics screenGraphics = new Graphics(0);
    private boolean fullScreen = false;

    protected Canvas() {}

    protected abstract void paint(Graphics g);

    public final void repaint() {
        MidpRuntime.requestRepaint();
    }

    public final void repaint(int x, int y, int width, int height) {
        MidpRuntime.requestRepaint();
    }

    public final void serviceRepaints() {
        MidpRuntime.serviceRepaintsNow();
    }

    public void setFullScreenMode(boolean mode) {
        this.fullScreen = mode;
        MidpRuntime.requestRepaint();
    }

    public boolean isDoubleBuffered() { return true; }
    public boolean hasPointerEvents() { return false; }
    public boolean hasPointerMotionEvents() { return false; }
    public boolean hasRepeatEvents() { return true; }

    public int getGameAction(int keyCode) {
        return NativeBridge.cInputGameAction(keyCode);
    }

    public int getKeyCode(int gameAction) {
        return NativeBridge.cInputKeyCode(gameAction);
    }

    public String getKeyName(int keyCode) {
        if (keyCode >= 48 && keyCode <= 57) return String.valueOf((char) keyCode);
        switch (keyCode) {
            case KEY_STAR: return "*";
            case KEY_POUND: return "#";
            case -1: return "UP";
            case -2: return "DOWN";
            case -3: return "LEFT";
            case -4: return "RIGHT";
            case -5: return "SELECT";
            case -6: return "SOFT1";
            case -7: return "SOFT2";
            default: return "KEY_" + keyCode;
        }
    }

    protected void showNotify() {}
    protected void hideNotify() {}
    protected void keyPressed(int keyCode) {}
    protected void keyRepeated(int keyCode) {}
    protected void keyReleased(int keyCode) {}
    protected void pointerPressed(int x, int y) {}
    protected void pointerReleased(int x, int y) {}
    protected void pointerDragged(int x, int y) {}

    @Override
    public void internalShowNotify(boolean s) {
        super.internalShowNotify(s);
        if (s) showNotify();
        else hideNotify();
    }

    @Override
    public void internalRender() {
        screenGraphics.reset(getWidth(), getHeight());
        paint(screenGraphics);
    }

    @Override
    public void internalKeyEvent(int keyCode, boolean pressed) {
        if (pressed) {
            if (!fullScreen && dispatchSoftkey(keyCode)) return;
            keyPressed(keyCode);
        } else {
            keyReleased(keyCode);
        }
    }

    @Override
    public void internalKeyRepeated(int keyCode) {
        keyRepeated(keyCode);
    }
}
