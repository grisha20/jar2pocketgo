package javax.microedition.lcdui;

import jar2pocketgo.MidpRuntime;
import jar2pocketgo.NativeBridge;

public abstract class CustomItem extends Item {
    protected static final int TRAVERSE_HORIZONTAL = 1;
    protected static final int TRAVERSE_VERTICAL   = 2;
    protected static final int KEY_PRESS           = 4;
    protected static final int KEY_RELEASE         = 8;
    protected static final int KEY_REPEAT          = 16;
    protected static final int POINTER_PRESS       = 32;
    protected static final int POINTER_RELEASE     = 64;
    protected static final int POINTER_DRAG        = 128;
    protected static final int NONE                = 0x00;

    private int lastContentW = -1;
    private int lastContentH = -1;

    protected CustomItem(String label) {
        super(label);
    }

    public int getGameAction(int keyCode) {
        return NativeBridge.cInputGameAction(keyCode);
    }

    protected final int getInteractionModes() {
        return TRAVERSE_HORIZONTAL | TRAVERSE_VERTICAL | KEY_PRESS | KEY_RELEASE | KEY_REPEAT;
    }

    protected abstract int getMinContentWidth();
    protected abstract int getMinContentHeight();
    protected abstract int getPrefContentWidth(int height);
    protected abstract int getPrefContentHeight(int width);
    protected abstract void paint(Graphics g, int w, int h);

    protected void sizeChanged(int w, int h) {}

    @Override
    protected final void invalidate() {
        super.invalidate();
    }

    protected final void repaint() {
        MidpRuntime.requestRepaint();
    }

    protected final void repaint(int x, int y, int w, int h) {
        MidpRuntime.requestRepaint();
    }

    protected boolean traverse(int dir, int viewportWidth, int viewportHeight, int[] visRect_inout) {
        return false;
    }

    protected void traverseOut() {}

    protected void keyPressed(int keyCode) {}
    protected void keyReleased(int keyCode) {}
    protected void keyRepeated(int keyCode) {}

    protected void pointerPressed(int x, int y) {}
    protected void pointerReleased(int x, int y) {}
    protected void pointerDragged(int x, int y) {}

    protected void showNotify() {}
    protected void hideNotify() {}

    @Override
    public int getPreferredWidth() {
        int minW = Math.max(0, getMinContentWidth());
        int prefW = getPrefContentWidth(-1);
        return Math.max(minW, prefW);
    }

    @Override
    public int getPreferredHeight() {
        int minH = Math.max(0, getMinContentHeight());
        int prefH = getPrefContentHeight(-1);
        return Math.max(minH, prefH);
    }

    @Override
    boolean isInteractive() { return true; }

    private int computeContentWidth(int availW, int contentH) {
        int minW = Math.max(1, getMinContentWidth());
        int prefW = getPrefContentWidth(contentH);
        int cw = Math.max(minW, prefW);
        if (availW > 0 && cw > availW) cw = availW;
        return cw;
    }

    private int computeContentHeight(int availW) {
        int minH = Math.max(1, getMinContentHeight());
        int prefH = getPrefContentHeight(availW);
        return Math.max(minH, prefH);
    }

    @Override
    int internalMeasureHeight(Font f, int width) {
        int h = computeContentHeight(width);
        if (getLabel() != null && getLabel().length() > 0) h += f.getHeight() + 2;
        return h;
    }

    @Override
    void internalPaint(Graphics g, int x, int y, int w, boolean focused) {
        Font f = Font.getDefaultFont();
        int cy = y;
        if (getLabel() != null && getLabel().length() > 0) {
            g.setFont(f);
            g.setColor(0x90B0D0);
            g.drawString(getLabel(), x, cy, Graphics.TOP | Graphics.LEFT);
            cy += f.getHeight() + 2;
        }
        int ch = computeContentHeight(w);
        int cw = computeContentWidth(w, ch);
        if (cw != lastContentW || ch != lastContentH) {
            lastContentW = cw;
            lastContentH = ch;
            sizeChanged(cw, ch);
        }

        int savedTx = g.getTranslateX();
        int savedTy = g.getTranslateY();
        int savedCx = g.getClipX();
        int savedCy = g.getClipY();
        int savedCw = g.getClipWidth();
        int savedCh = g.getClipHeight();
        int savedColor = g.getColor();
        int savedStroke = g.getStrokeStyle();
        Font savedFont = g.getFont();

        g.translate(x, cy);
        g.clipRect(0, 0, cw, ch);
        try {
            paint(g, cw, ch);
        } finally {
            g.translate(savedTx - g.getTranslateX(), savedTy - g.getTranslateY());
            g.setClip(savedCx, savedCy, savedCw, savedCh);
            g.setColor(savedColor);
            g.setStrokeStyle(savedStroke);
            g.setFont(savedFont);
        }
    }

    @Override
    boolean internalKey(int keyCode) {
        keyPressed(keyCode);
        return false;
    }

    @Override
    void internalKeyRelease(int keyCode) {
        keyReleased(keyCode);
    }

    @Override
    void internalKeyRepeat(int keyCode) {
        keyRepeated(keyCode);
    }

    @Override
    void internalShowNotify(boolean shown) {
        if (shown) showNotify();
        else hideNotify();
    }
}
