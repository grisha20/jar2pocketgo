package javax.microedition.lcdui;

import java.util.Vector;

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

    private static Vector<String> wrapLines(Font f, String s, int maxWidth) {
        Vector<String> out = new Vector<String>();
        if (s == null || s.length() == 0) return out;
        int len = s.length();
        /* Trim a single trailing newline because Form already advances to a new row per item. */
        if (len > 0 && s.charAt(len - 1) == '\n') {
            len--;
            if (len > 0 && s.charAt(len - 1) == '\r') len--;
        }
        int start = 0;
        while (start <= len) {
            int nl = s.indexOf('\n', start);
            if (nl < 0 || nl > len) nl = len;
            int segEnd = nl;
            if (segEnd > start && s.charAt(segEnd - 1) == '\r') segEnd--;
            wrapParagraph(f, s, start, segEnd, maxWidth, out);
            if (nl >= len) break;
            start = nl + 1;
        }
        return out;
    }

    private static void wrapParagraph(Font f, String s, int start, int end, int maxWidth, Vector<String> out) {
        if (start >= end) {
            out.addElement("");
            return;
        }
        if (maxWidth <= 0) {
            out.addElement(s.substring(start, end));
            return;
        }
        int pos = start;
        while (pos < end) {
            int lineEnd = pos;
            int lastSpace = -1;
            while (lineEnd < end) {
                char c = s.charAt(lineEnd);
                if (c == ' ' || c == '\t') lastSpace = lineEnd;
                int w = f.substringWidth(s, pos, lineEnd - pos + 1);
                if (w > maxWidth && lineEnd > pos) {
                    break;
                }
                lineEnd++;
            }
            if (lineEnd < end && lastSpace > pos) {
                out.addElement(s.substring(pos, lastSpace));
                pos = lastSpace + 1;
                while (pos < end && s.charAt(pos) == ' ') pos++;
            } else {
                out.addElement(s.substring(pos, lineEnd));
                pos = lineEnd;
            }
        }
    }

    @Override
    int internalMeasureHeight(Font f, int width) {
        Font use = this.font != null ? this.font : f;
        int h = 0;
        if (getLabel() != null && getLabel().length() > 0) h += f.getHeight() + 2;
        if (text != null && text.length() > 0) {
            Vector<String> lines = wrapLines(use, text, width);
            h += Math.max(1, lines.size()) * (use.getHeight() + 1) + 1;
        } else if (h == 0) {
            h = use.getHeight() + 2;
        }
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
            Font use = this.font != null ? this.font : f;
            g.setFont(use);
            g.setColor(appearanceMode == BUTTON ? 0x60C0FF : 0xF0F4F8);
            int step = use.getHeight() + 1;
            Vector<String> lines = wrapLines(use, text, w);
            for (int i = 0; i < lines.size(); i++) {
                String line = lines.elementAt(i);
                if (line.length() > 0) {
                    g.drawString(line, x, cy, Graphics.TOP | Graphics.LEFT);
                }
                cy += step;
            }
        }
    }
}
