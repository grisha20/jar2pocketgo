package javax.microedition.lcdui;

public class Gauge extends Item {
    public static final int INDEFINITE = -1;
    public static final int CONTINUOUS_IDLE = 0;
    public static final int INCREMENTAL_IDLE = 1;
    public static final int CONTINUOUS_RUNNING = 2;
    public static final int INCREMENTAL_UPDATING = 3;

    private final boolean interactive;
    private int maxValue;
    private int value;

    public Gauge(String label, boolean interactive, int maxValue, int initialValue) {
        super(label);
        this.interactive = interactive;
        this.maxValue = maxValue;
        setValue(initialValue);
    }

    public void setValue(int value) {
        if (maxValue > 0) {
            if (value < 0) value = 0;
            if (value > maxValue) value = maxValue;
        }
        this.value = value;
        invalidate();
    }

    public int getValue() { return value; }

    public void setMaxValue(int maxValue) {
        this.maxValue = maxValue;
        if (maxValue > 0 && value > maxValue) value = maxValue;
        invalidate();
    }

    public int getMaxValue() { return maxValue; }
    @Override
    boolean isInteractive() { return interactive; }

    @Override
    int internalMeasureHeight(Font f, int width) {
        int h = 16;
        if (getLabel() != null && getLabel().length() > 0) h += f.getHeight() + 2;
        return h;
    }

    @Override
    void internalPaint(Graphics g, int x, int y, int w, boolean focused) {
        Font f = Font.getDefaultFont();
        int cy = y;
        if (getLabel() != null && getLabel().length() > 0) {
            g.setFont(f);
            g.setColor(focused ? 0xFFE060 : 0x90B0D0);
            g.drawString(getLabel(), x, cy, Graphics.TOP | Graphics.LEFT);
            cy += f.getHeight() + 2;
        }
        g.setColor(focused ? 0x60A0F0 : 0x506070);
        g.drawRect(x, cy, w - 4, 10);
        if (maxValue > 0) {
            int fillW = ((w - 6) * value) / maxValue;
            g.setColor(0x30B060);
            if (fillW > 0) g.fillRect(x + 1, cy + 1, fillW, 9);
        }
    }

    @Override
    boolean internalKey(int keyCode) {
        if (!interactive || maxValue <= 0) return false;
        if (keyCode == -3 || keyCode == Canvas.KEY_NUM4) {
            if (value > 0) { value--; notifyStateChanged(); invalidate(); }
            return true;
        }
        if (keyCode == -4 || keyCode == Canvas.KEY_NUM6) {
            if (value < maxValue) { value++; notifyStateChanged(); invalidate(); }
            return true;
        }
        return false;
    }
}
