package javax.microedition.lcdui;

public class TextField extends Item {
    public static final int ANY          = 0;
    public static final int EMAILADDR    = 1;
    public static final int NUMERIC      = 2;
    public static final int PHONENUMBER  = 3;
    public static final int URL          = 4;
    public static final int DECIMAL      = 5;
    public static final int PASSWORD     = 0x10000;
    public static final int UNEDITABLE   = 0x20000;
    public static final int SENSITIVE    = 0x40000;
    public static final int NON_PREDICTIVE = 0x80000;
    public static final int INITIAL_CAPS_WORD = 0x100000;
    public static final int INITIAL_CAPS_SENTENCE = 0x200000;
    public static final int CONSTRAINT_MASK = 0xFFFF;

    private static final String CHARSET =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 _-.,!?";

    private StringBuilder text;
    private int maxSize;
    private int constraints;
    private int charIdx = 0;

    public TextField(String label, String text, int maxSize, int constraints) {
        super(label);
        this.maxSize = maxSize > 0 ? maxSize : 64;
        this.constraints = constraints;
        this.text = new StringBuilder(text != null ? text : "");
    }

    public String getString() { return text.toString(); }

    public void setString(String text) {
        this.text.setLength(0);
        if (text != null) {
            this.text.append(text.length() > maxSize ? text.substring(0, maxSize) : text);
        }
        invalidate();
    }

    public int size() { return text.length(); }
    public int getMaxSize() { return maxSize; }
    public int setMaxSize(int maxSize) { this.maxSize = maxSize > 0 ? maxSize : 1; return this.maxSize; }
    public void setConstraints(int constraints) { this.constraints = constraints; }
    public int getConstraints() { return constraints; }
    public int getCaretPosition() { return text.length(); }

    @Override
    boolean isInteractive() { return (constraints & UNEDITABLE) == 0; }

    @Override
    int internalMeasureHeight(Font f, int width) {
        int h = f.getHeight() + 8;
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
        g.setColor(0x101820);
        g.fillRect(x, cy, w - 4, f.getHeight() + 4);
        g.setColor(focused ? 0x60A0F0 : 0x405060);
        g.drawRect(x, cy, w - 4, f.getHeight() + 4);
        String shown = (constraints & PASSWORD) != 0 ? "****" : text.toString();
        if (focused && (constraints & UNEDITABLE) == 0) {
            shown = shown + "[" + CHARSET.charAt(charIdx) + "]";
        }
        g.setColor(0xFFFFFF);
        g.drawString(shown, x + 3, cy + 2, Graphics.TOP | Graphics.LEFT);
    }

    @Override
    boolean internalKey(int keyCode) {
        if ((constraints & UNEDITABLE) != 0) return false;
        if (keyCode >= Canvas.KEY_NUM0 && keyCode <= Canvas.KEY_NUM9) {
            if (text.length() < maxSize) {
                text.append((char) keyCode);
                notifyStateChanged();
                invalidate();
            }
            return true;
        }
        if (keyCode == -3) { /* LEFT: prev char */
            charIdx = (charIdx + CHARSET.length() - 1) % CHARSET.length();
            invalidate();
            return true;
        }
        if (keyCode == -4) { /* RIGHT: next char */
            charIdx = (charIdx + 1) % CHARSET.length();
            invalidate();
            return true;
        }
        if (keyCode == -5 || keyCode == Canvas.KEY_NUM5) { /* FIRE: append char */
            if (text.length() < maxSize) {
                text.append(CHARSET.charAt(charIdx));
                notifyStateChanged();
                invalidate();
            }
            return true;
        }
        if (keyCode == Canvas.KEY_STAR && text.length() > 0) { /* * = backspace */
            text.setLength(text.length() - 1);
            notifyStateChanged();
            invalidate();
            return true;
        }
        return false;
    }
}
