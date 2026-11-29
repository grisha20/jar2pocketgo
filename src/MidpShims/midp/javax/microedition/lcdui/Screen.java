package javax.microedition.lcdui;

public abstract class Screen extends Displayable {
    private final Graphics screenGfx = new Graphics(0);

    protected int contentTop(Font f) {
        int top = 2;
        if (getTitle() != null && getTitle().length() > 0) {
            top = f.getHeight() + 6;
        }
        return top;
    }

    protected int contentBottom(Font f, int h) {
        return h - (f.getHeight() + 6);
    }

    protected abstract void paintScreen(Graphics g, int x, int y, int w, int h);

    @Override
    public final void internalRender() {
        int w = getWidth();
        int h = getHeight();
        screenGfx.reset(w, h);
        Font f = Font.getDefaultFont();
        screenGfx.setFont(f);

        screenGfx.setColor(0x141A24);
        screenGfx.fillRect(0, 0, w, h);

        int top = contentTop(f);
        if (getTitle() != null && getTitle().length() > 0) {
            screenGfx.setColor(0x202C3D);
            screenGfx.fillRect(0, 0, w, top);
            screenGfx.setColor(0xFFE080);
            screenGfx.drawString(getTitle(), 6, 3, Graphics.TOP | Graphics.LEFT);
            screenGfx.setColor(0x3A4E6C);
            screenGfx.drawLine(0, top - 1, w, top - 1);
        }

        int bot = contentBottom(f, h);
        screenGfx.setClip(0, top, w, bot - top);
        paintScreen(screenGfx, 4, top + 2, w - 8, bot - top - 4);
        screenGfx.setClip(0, 0, w, h);

        screenGfx.setColor(0x1C2430);
        screenGfx.fillRect(0, bot, w, h - bot);
        screenGfx.setColor(0x3A4E6C);
        screenGfx.drawLine(0, bot, w, bot);

        Command left = findLeftCommand();
        Command right = findRightCommand();
        if (left != null) {
            screenGfx.setColor(0x80D0FF);
            screenGfx.drawString(left.getLabel(), 6, bot + 3, Graphics.TOP | Graphics.LEFT);
        }
        if (right != null) {
            screenGfx.setColor(0xFF9090);
            screenGfx.drawString(right.getLabel(), w - 6, bot + 3, Graphics.TOP | Graphics.RIGHT);
        }
    }
}
