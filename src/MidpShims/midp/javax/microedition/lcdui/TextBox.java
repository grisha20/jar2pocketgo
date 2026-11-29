package javax.microedition.lcdui;

public class TextBox extends Screen {
    private final TextField field;

    public TextBox(String title, String text, int maxSize, int constraints) {
        setTitle(title);
        this.field = new TextField(null, text, maxSize, constraints);
    }

    public String getString() { return field.getString(); }
    public void setString(String text) { field.setString(text); }
    public int size() { return field.size(); }
    public int getMaxSize() { return field.getMaxSize(); }
    public int setMaxSize(int maxSize) { return field.setMaxSize(maxSize); }
    public void setConstraints(int constraints) { field.setConstraints(constraints); }
    public int getConstraints() { return field.getConstraints(); }
    public int getCaretPosition() { return field.getCaretPosition(); }

    public int getChars(char[] data) {
        String s = getString();
        int n = s.length();
        s.getChars(0, n, data, 0);
        return n;
    }

    public void setChars(char[] data, int offset, int length) {
        setString(data != null ? new String(data, offset, length) : "");
    }

    public void insert(String src, int position) {
        String s = getString();
        if (position < 0) position = 0;
        if (position > s.length()) position = s.length();
        setString(s.substring(0, position) + (src != null ? src : "") + s.substring(position));
    }

    public void delete(int offset, int length) {
        String s = getString();
        if (offset < 0 || length <= 0 || offset >= s.length()) return;
        int end = Math.min(s.length(), offset + length);
        setString(s.substring(0, offset) + s.substring(end));
    }

    @Override
    protected void paintScreen(Graphics g, int x, int y, int w, int h) {
        field.internalPaint(g, x, y + 6, w, true);
        g.setFont(Font.getFont(Font.FACE_SYSTEM, Font.STYLE_PLAIN, Font.SIZE_SMALL));
        g.setColor(0x90A8C0);
        g.drawString("L/R: char  A: add  *: del", x + 2, y + 40, Graphics.TOP | Graphics.LEFT);
    }

    @Override
    public void internalKeyEvent(int keyCode, boolean pressed) {
        if (!pressed) return;
        if (dispatchSoftkey(keyCode)) return;
        field.internalKey(keyCode);
    }
}
