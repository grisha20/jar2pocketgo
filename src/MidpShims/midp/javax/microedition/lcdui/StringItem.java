package javax.microedition.lcdui;

public class StringItem extends Item {
    private String text;
    private Font font = Font.getDefaultFont();
    private final int appearanceMode;

    public StringItem(String label, String text) {
        this(label, text, PLAIN);
    }

    public StringItem(String label, String text, int appearanceMode) {
        super(label);
        this.text = text;
        this.appearanceMode = appearanceMode;
    }

    public String getText() { return text; }
    public void setText(String text) {
        this.text = text;
        invalidate();
    }

    public int getAppearanceMode() { return appearanceMode; }
    public Font getFont() { return font; }
    public void setFont(Font font) {
        this.font = font != null ? font : Font.getDefaultFont();
        invalidate();
    }

    @Override
    int internalMeasureHeight(Font f, int width) {
        Font use = this.font != null ? this.font : f;
        int h = use.getHeight() + 4;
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
        if (text != null && text.length() > 0) {
            g.setFont(font);
            g.setColor(appearanceMode == BUTTON ? 0x60C0FF : 0xF0F4F8);
            g.drawString(text, x, cy, Graphics.TOP | Graphics.LEFT);
        }
    }
}
